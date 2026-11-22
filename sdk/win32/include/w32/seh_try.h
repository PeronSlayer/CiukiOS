/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors.
 *
 * fx-q3cpu round 3 (lead decision 2026-11-21 18:30 item 4): Wine 10.0's
 * __TRY / __EXCEPT_PAGE_FAULT / __ENDTRY for i386 (include/wine/exception.h
 * 142-192) over the Win32 core's own structured exception handling:
 *   - the frame is a w32_seh registration pushed on the TEB chain, which the
 *     core's dispatcher (ntdll/exception.c w32_dispatch_exception, reached
 *     from KiUserExceptionDispatcher) walks;
 *   - its handler (ntdll/seh_try.c) is Wine's
 *     __wine_exception_handler_page_fault with unwind_frame/unwind_target
 *     (dlls/winecrt0/exception.c 67-152): only an access violation, then the
 *     core's RtlUnwind (w32_unwind) to the frame, the frame popped, and a
 *     jump back into the __EXCEPT block;
 *   - Wine's __wine_setjmpex/__wine_longjmp (dlls/winecrt0/setjmp.c 30-51:
 *     EBP, EBX, EDI, ESI, ESP, EIP) are the compiler's __builtin_setjmp and
 *     __builtin_longjmp: the frame and stack pointers and the resume address
 *     are kept, and every other register is treated as clobbered at the
 *     setjmp, so no hand-written assembly is needed.
 * As in Wine, locals assigned inside __TRY have indeterminate values in the
 * __EXCEPT block; the caller must not rely on them there. */
#ifndef W32_SEH_TRY_H
#define W32_SEH_TRY_H
#include <w32/ntdll.h>
struct w32_try_frame {
    struct w32_seh frame; /* first: the registration the TEB chain names */
    void *jmp[5];         /* __builtin_setjmp's buffer */
};
LONG w32_exception_handler_page_fault(struct w32_exception *, struct w32_seh *, struct w32_context *,
                                      struct w32_seh **);
static inline void w32_push_frame(struct w32_seh *frame) {
    struct w32_teb *teb = NtCurrentTeb();
    frame->Prev = teb->Tib.ExceptionList;
    teb->Tib.ExceptionList = frame;
}
static inline void w32_pop_frame(struct w32_seh *frame) { NtCurrentTeb()->Tib.ExceptionList = frame->Prev; }

#define __TRY \
    do { struct w32_try_frame __f; \
         int __first = 1; \
         for (;;) if (!__first) \
         { \
             do {

#define __EXCEPT_PAGE_FAULT \
             } while (0); \
             w32_pop_frame(&__f.frame); \
             break; \
         } else { \
             __f.frame.Handler = w32_exception_handler_page_fault; \
             if (__builtin_setjmp(__f.jmp)) { \
                 do {

#define __ENDTRY \
                 } while (0); \
                 break; \
             } \
             w32_push_frame(&__f.frame); \
             __first = 0; \
         } \
    } while (0);
#endif
