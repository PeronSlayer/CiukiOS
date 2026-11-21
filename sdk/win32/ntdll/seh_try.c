/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors.
 *
 * fx-q3cpu round 3: the handler of __EXCEPT_PAGE_FAULT (w32/seh_try.h), Wine
 * 10.0 dlls/winecrt0/exception.c __wine_exception_handler_page_fault with its
 * unwind_frame and unwind_target, over the core's SEH. Nothing is reported
 * or logged: an access violation inside the __TRY block resumes in its
 * __EXCEPT block, any other exception continues the search. */
#include <w32/seh_try.h>
LONG w32_exception_handler_page_fault(struct w32_exception *record, struct w32_seh *frame,
                                      struct w32_context *context, struct w32_seh **dispatcher) {
    (void)dispatcher;
    if (record->ExceptionFlags & (EXCEPTION_UNWINDING | EXCEPTION_EXIT_UNWIND | EXCEPTION_NESTED_CALL))
        return ExceptionContinueSearch;
    if (record->ExceptionCode != 0xc0000005u) /* STATUS_ACCESS_VIOLATION */
        return ExceptionContinueSearch;
    /* unwind_frame: RtlUnwind to this frame, so every frame above it (the
     * dispatcher's own nested-exception guard included) gets its unwind
     * call; NT and Wine raise when the unwind itself fails. */
    NTSTATUS status = w32_unwind(frame, record, context);
    if (status)
        RtlRaiseStatus(status);
    /* unwind_target: the chain is now this frame; pop it and resume at the
     * setjmp of __EXCEPT_PAGE_FAULT, in the frame of the __TRY's function. */
    w32_pop_frame(frame);
    __builtin_longjmp(((struct w32_try_frame *)frame)->jmp, 1);
}
