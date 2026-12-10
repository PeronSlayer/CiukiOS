/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors. */
#ifdef _WIN32
#define CAP _RtlCaptureContext@4
#define RAISE _RtlRaiseException@4
#define RAISE_C _w32_raise_c@8
#define UNWIND _RtlUnwind@16
#define UNWIND_C _w32_unwind_c@20
#define TRACE_ENTRY _w32_trace_entry
#define TRACE_RETURN _w32_trace_return
#define TRACE_GATES _w32_trace_return_gates
#define TRACE_ENTER_C _w32_trace_enter_c
#define TRACE_LEAVE_C _w32_trace_leave_c
#else
#define CAP RtlCaptureContext
#define RAISE RtlRaiseException
#define RAISE_C w32_raise_c
#define UNWIND RtlUnwind
#define UNWIND_C w32_unwind_c
#define TRACE_ENTRY w32_trace_entry
#define TRACE_RETURN w32_trace_return
#define TRACE_GATES w32_trace_return_gates
#define TRACE_ENTER_C w32_trace_enter_c
#define TRACE_LEAVE_C w32_trace_leave_c
#endif
#include "trace_gates.h"
/* w32crash: RtlCaptureContext names CONTROL|INTEGER|SEGMENTS|FLOAT only;
 * the debug-register fields of this stack CONTEXT would hold whatever the
 * stack held. Handlers of the user-mode dispatch read them (Windows hands
 * them the thread's real, zero, debug registers): clear them. */
#define CLEAR_DEBUG \
    movl $0,4(%esp); movl $0,8(%esp); movl $0,12(%esp); \
    movl $0,16(%esp); movl $0,20(%esp); movl $0,24(%esp)
.text
/* The IAT thunk pushes its descriptor and jumps here. C replaces that
 * word with the true target and (only after saving it) the return slot
 * with TRACE_RETURN. All argument/register/stack-cleanup conventions pass
 * through unchanged. Preserve x87 even on the pre-FXSR baseline; the
 * integer-only helpers are compiled without SSE/MMX. Preserve DF and clear
 * it for C, and align the helper stack independently of the caller's ABI. */
.macro TRACE_HELPER helper
    pushfl
    pushal
    movl %esp,%ebp
    cld
    subl $108,%esp
    fnsave (%esp)
    movl %esp,%ebx
    andl $-16,%esp
    subl $12,%esp
    pushl %ebp
    call \helper
    movl %ebx,%esp
    frstor (%esp)
    movl %ebp,%esp
    popal
    popfl
    ret
.endm
.globl TRACE_ENTRY
TRACE_ENTRY:
    TRACE_HELPER TRACE_ENTER_C
.globl TRACE_RETURN
TRACE_RETURN:
    /* A gateway has already pushed its immutable continuation index.
     * C restores the exact PC before looking for optional shadow metadata. */
    TRACE_HELPER TRACE_LEAVE_C

/* Fixed-size RX gateways: no executable allocation or code mutation on
 * entry. An index is never reused while the process can return through it. */
.globl TRACE_GATES
TRACE_GATES:
    .set trace_gate_index,0
    .rept W32_TRACE_RETURNS
    .byte 0x68
    .long trace_gate_index
    .byte 0xe9
    .long TRACE_RETURN-.-4
    .set trace_gate_index,trace_gate_index+1
    .endr

/* No FXSAVE: the baseline includes processors without FXSR. Capture FULL
 * plus the legacy FPU image. Kernel signal delivery supplies extended state. */
.globl CAP
CAP:
    pushl %eax
    movl 8(%esp),%eax
    movl $0x1000f,0(%eax)
    movl %edi,156(%eax)
    movl %esi,160(%eax)
    movl %ebx,164(%eax)
    movl %edx,168(%eax)
    movl %ecx,172(%eax)
    movl (%esp),%edx
    movl %edx,176(%eax)
    movl %ebp,180(%eax)
    movl 4(%esp),%edx
    movl %edx,184(%eax)
    leal 12(%esp),%edx
    movl %edx,196(%eax)
    xorl %edx,%edx
    movw %gs,%dx
    movl %edx,140(%eax)
    movw %fs,%dx
    movl %edx,144(%eax)
    movw %es,%dx
    movl %edx,148(%eax)
    movw %ds,%dx
    movl %edx,152(%eax)
    movw %cs,%dx
    movl %edx,188(%eax)
    movw %ss,%dx
    movl %edx,200(%eax)
    pushfl
    popl 192(%eax)
    fnsave 28(%eax)
    frstor 28(%eax)
    movl $0,136(%eax)
    popl %eax
    ret $4

.globl RAISE
RAISE:
    subl $716,%esp
    pushl %esp
    call CAP
    CLEAR_DEBUG
    leal 720(%esp),%eax
    movl %eax,196(%esp)
    movl 716(%esp),%eax
    movl %eax,184(%esp)
    /* Resume after stdcall consumes its one argument. */
    addl $4,196(%esp)
    movl %esp,%eax
    pushl %eax
    pushl 724(%esp)
    call RAISE_C
    ud2

.globl UNWIND
UNWIND:
    subl $716,%esp
    pushl %esp
    call CAP
    CLEAR_DEBUG
    leal 736(%esp),%eax
    movl %eax,196(%esp)
    movl 716(%esp),%eax
    movl %eax,184(%esp)
    movl %esp,%eax
    pushl %eax
    /* Each push advances the original argument by four bytes. */
    pushl 736(%esp)
    pushl 736(%esp)
    pushl 736(%esp)
    pushl 736(%esp)
    call UNWIND_C
    ud2
#ifndef _WIN32
.section .note.GNU-stack,"",@progbits
#endif
