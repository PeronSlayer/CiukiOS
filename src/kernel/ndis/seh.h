/* fx-ndis round 24 (lead decision 3): structured exception handling in the
 * isolated driver host, dispatched to the driver's frame-based handlers as
 * Windows/ReactOS dispatch a kernel-mode exception.
 *
 * Sources: ReactOS 0.4.15 sdk/lib/rtl/i386/except.c RtlDispatchException
 * (the registration chain from the per-thread block, each record inside the
 * stack and 4-aligned, dispositions ContinueExecution/ContinueSearch),
 * sdk/lib/rtl/exception.c and except_asm.s RtlUnwind (frames above the
 * target called with EXCEPTION_UNWINDING and removed), ntoskrnl/ke/i386/
 * traphdlr.c (which kernel-mode traps are dispatched and with which codes and
 * parameters), ntoskrnl/ke/i386/exp.c KiDispatchException (CONTEXT and
 * EXCEPTION_RECORD, Eip back on the int3 for STATUS_BREAKPOINT), and the
 * MSVC frame handler the pack's drivers import from NTOSKRNL.EXE,
 * _except_handler3, as sdk/lib/crt/wine/except_i386.c implements it (the
 * EH3 registration: Next, Handler, ScopeTable, TryLevel, then the frame's
 * saved EBP; [ebp-0x14] the EXCEPTION_POINTERS, [ebp-0x18] the saved ESP;
 * scope entries {previous level, filter, handler}; filters called with the
 * frame's EBP and the pointers as their argument; __finally blocks run by the
 * local unwind with the try level set to the enclosing one first; the
 * __except block entered with EBP of the frame).
 *
 * The kernel walks the chain itself; whenever a driver routine has to run
 * (an EH3 filter, a __finally block, a handler that is not _except_handler3)
 * the host is sent to it on its own stack below the exception data, with a
 * return address in the _except_handler3 veneer slot that traps back with
 * the routine's EAX (ndis_seh_return). The search, the unwind and the jump
 * to the __except block, or the resumption from the (possibly modified)
 * CONTEXT, then continue there. Only frames on the faulting callback's own
 * dispatch stack, and below any NT veneer loop still in progress on it, are
 * considered: unwinding never abandons a kernel-side loop. An exception no
 * frame handles, a fault while a dispatch is in progress, or any invalid
 * chain still quarantines the host. Bounded: at most NDIS_SEH_CALLS driver
 * calls and NDIS_SEH_STEPS chain steps per dispatch.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_SEH_H
#define CIUKI_NDIS_SEH_H
#include <stdbool.h>
#include <stdint.h>
#define NDIS_SEH_CONTEXT 0x2ccu      /* x86 CONTEXT */
#define NDIS_SEH_RECORD 0x50u        /* EXCEPTION_RECORD */
#define NDIS_SEH_AREA (NDIS_SEH_CONTEXT+NDIS_SEH_RECORD+16u)
#define NDIS_SEH_HEADROOM 1024u    /* stack left below the data for filters and __finally blocks */
#define NDIS_SEH_CALLS 256u
#define NDIS_SEH_STEPS 4096u
#define NDIS_SEH_LOOPS 8u
#define NDIS_SEH_STUB 6u             /* the return stub's offset in the _except_handler3 slot */
#define NDIS_SEH_STUB_TRAP 20u       /* EIP after its int 80h */
#define NDIS_SEH_OPERATION 0x5345u   /* the stub's NT operation, outside the export slots */
#define NDIS_SEH_END 0xffffffffu     /* EXCEPTION_CHAIN_END, TRYLEVEL_END */
#define NDIS_SEH_UNWINDING 2u        /* EXCEPTION_UNWINDING */
#define NDIS_SEH_NONCONTINUABLE 1u
/* NT codes of the dispatched traps. */
#define NDIS_SEH_ACCESS_VIOLATION 0xc0000005u
#define NDIS_SEH_BREAKPOINT 0x80000003u
#define NDIS_SEH_DIVIDE 0xc0000094u
#define NDIS_SEH_OVERFLOW 0xc0000095u
#define NDIS_SEH_ILLEGAL 0xc000001du
struct ndis_seh_regs { uint32_t eax,ecx,edx,ebx,esp,ebp,esi,edi,eip,eflags; };
struct ndis_seh {
    void *context;
    int (*read)(void *,uint32_t address,void *,uint32_t bytes);
    int (*write)(void *,uint32_t address,const void *,uint32_t bytes);
    bool (*executable)(void *,uint32_t address);
    /* The per-thread block (NT_TIB: ExceptionList at +0), the imported
     * _except_handler3 veneer and the return stub (eh3+NDIS_SEH_STUB). */
    uint32_t tib,eh3;
    /* A dispatch in progress. */
    bool active;uint8_t phase;
    uint32_t low,floor,fault_esp,record,context_record,pointers,area;
    uint32_t frame,level,target,target_level,handled_frame;
    bool examining;
    unsigned calls,steps,dispatched,handled;
    /* NT veneer loops in progress (the veneer frame, the callback depth). */
    struct { uint32_t frame;uint8_t depth; } loop[NDIS_SEH_LOOPS];
    unsigned loops;bool loop_overflow;
};
/* A trap the host may dispatch: its NT code and parameters; 1 + the
 * parameter count, or 0 (not dispatched: the fault quarantines as before). vector, error code and CR2 of the trap;
 * opcode bytes at EIP for #GP (RDMSR/WRMSR raise an access violation). */
unsigned ndis_seh_code(unsigned vector,uint32_t error,uint32_t cr2,const uint8_t opcode[2],uint32_t *code,uint32_t params[2]);
/* Start a dispatch for the trap at regs (low/high: the faulting callback's
 * dispatch stack, depth: its callback depth). 1: regs now run a driver
 * routine or resume; 0: unhandled (quarantine). */
int ndis_seh_raise(struct ndis_seh *,struct ndis_seh_regs *,uint32_t code,unsigned count,const uint32_t *params,
                   uint32_t low,uint32_t high,uint8_t depth);
/* The return stub trapped (regs at the trap, result its EAX). 1: continue
 * with regs; 0: invalid or unhandled (quarantine). */
int ndis_seh_return(struct ndis_seh *,struct ndis_seh_regs *,uint32_t result);
/* An NT veneer loop asked for a call (active) or finished at frame. */
void ndis_seh_loop(struct ndis_seh *,uint32_t frame,uint8_t depth,bool active);
void ndis_seh_reset(struct ndis_seh *);
#endif
