/* fx-tdfxfin Part 11: trapped user windows. A driver that hands a process a
 * pointer to device memory without mapping the device into the process
 * (Glide's grLfbLock pointer, docs/design/f7-family-3dfx-voodoo.md) leaves
 * that range reserved without access. Every access the process makes there
 * raises a page fault; the driver's fault hook (display_addin.user_fault)
 * then calls user_trap_execute, which executes the faulting instruction for
 * the faulting thread: each operand byte inside the window reaches the
 * driver's operand callback, in the processor's order (read before write
 * for read-modify-write, source before destination for MOVS), as accesses
 * of the instruction's own width where that width is 1, 2 or 4 bytes and as
 * the processor's ascending doubleword pieces of a wider operand (x87,
 * MMX, SSE); every other memory byte is the process's own memory with its
 * user permissions.
 *
 * Executors (vm/user_trap.c): the CiukiOS memory-operand emulator
 * (vm/vga_x86.h) for the integer instructions it implements; for the rest,
 * Intel SDM Vol. 2 semantics in user_trap.c: LOCK-prefixed read-modify-
 * writes, CMOVcc, BT/BTS/BTR/BTC, SHLD/SHRD, CMPXCHG, CMPXCHG8B, XADD,
 * BSF/BSR, POPCNT/LZCNT/TZCNT, PUSH/POP/CALL/JMP through memory, BOUND,
 * LDS/LES/LFS/LGS/LSS and MOV Sreg, SGDT/SIDT/SLDT/STR/SMSW, every x87
 * memory form (the kernel's isolated x87 evaluators, arch/x87_store.asm and
 * arch/x87_load.asm, on the thread's own FPU state), and the MMX/SSE/SSE2/
 * SSE3 data-transfer instructions (MOVD/MOVQ/MOVNTQ, MOVUPS/MOVAPS/
 * MOVNTPS/MOVSS/MOVLPS/MOVHPS and their PD/SD forms, MOVDQA/MOVDQU/MOVNTDQ,
 * MOVNTI, LDDQU, MOVDDUP/MOVSLDUP/MOVSHDUP, PINSRW, MASKMOVQ/MASKMOVDQU,
 * FXSAVE/FXRSTOR, LDMXCSR/STMXCSR, CLFLUSH/CLFLUSHOPT/CLWB) on the
 * thread's FPU image.
 *
 * fx-tdfxfin Part 12: every other instruction whose ModRM memory operand
 * touches the window (MMX/SSE/SSE2/SSE3/SSSE3/SSE4/SSE4a/AES/PCLMUL/SHA/
 * GFNI arithmetic and conversions, the 0F 0F (3DNow!), 0F 38 and 0F 3A
 * maps, far CALL/JMP m16:16/m16:32, VERR/VERW/LAR/LSL, ARPL, the system
 * loads, MOVBE/CRC32/ADCX/ADOX/MOVDIRI and the VEX-encoded BMI1/BMI2 GPR
 * forms) is executed by the processor itself: the operand bytes are copied
 * between the window and a per-thread scratch page at the same page offset,
 * a copy of the instruction whose memory operand addresses that page
 * (absolute disp32, no base or index register, so every register keeps its
 * value) runs once in ring 3 with EFLAGS.TF set, and the single-step #DB
 * (arch/trap.c) completes it: stores reach the window, EIP becomes the end
 * of the original instruction (the processor's own length), TF is the
 * program's again. Every exception the copy raises is delivered at the
 * original instruction with the original registers (faults leave no state:
 * Intel SDM Vol. 3A 6.5). The XSAVE family and every VEX vector or EVEX
 * form raise #UD before any memory access while CR4.OSXSAVE is clear (SDM
 * Vol. 2 XSAVE "#UD if CR4.OSXSAVE[bit 18] = 0" and the VEX/EVEX exception
 * classes of Vol. 2A chapter 2), which CiukiOS never sets:
 * they never reach a window, and the executor raises #UD for the XSAVE
 * family when the platform reports OSXSAVE clear.
 * Alignment checks (CR0.AM, EFLAGS.AC, CPL3) and data breakpoints (DR0-DR3,
 * DR7) behave as on the bare page: the processor checks a faulting access
 * for #AC before the page walk (measured, tests/host/user_trap_test.c), the
 * executors check each further access of the same instruction (the stack
 * of PUSH/POP/CALL m, the other operand of MOVS/CMPS), the copy runs at the
 * operand's own page offset, a burst is a single instruction while either
 * is active, and every window access is compared with the thread's enabled
 * data breakpoints after its instruction (or string element) retires: a hit
 * raises #DB with DR6's B bits, as the processor reports a data breakpoint
 * (SDM Vol. 3B 18.2.4, 18.2.5, 18.3.1.2).
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_USER_TRAP_H
#define CIUKI_USER_TRAP_H
#include <stdbool.h>
#include <stdint.h>
#include <ciuki/arch.h>
#include <ciuki/ckm_export.h>

struct uaddr;

/* The user linear range [base, base + bytes). operand: one access of 1, 2 or
 * 4 bytes at `offset` from base (never crossing the window's end); a store
 * passes *value, a load returns it there. 0 or a negative errno; an error
 * stops the instruction and the fault is delivered. */
struct user_trap_window {
    uint32_t base, bytes;
    void *ctx;
    int (*operand)(void *ctx, uint32_t offset, unsigned bytes, bool store, uint32_t *value);
};
struct user_trap_result {
    uint32_t instructions;           /* executed and retired */
    uint32_t operands;               /* window operands of those instructions */
    uint32_t elements;               /* string elements retired by an interrupted string instruction */
    uint32_t extended;               /* instructions retired by the executors beside the emulator */
    uint32_t stepped;                /* Part 12: an instruction copy armed (1) or completed (2) */
    uint32_t dr6;                    /* Part 12: DR6 of a raised #DB (B0-B3, BS) */
    int status;                      /* CVX_* of the last emulator attempt */
    int error;                       /* first operand callback error, or 0 */
};
/* The instruction at tf->eip faulted at `address` inside w. Executes it and
 * then a bounded burst of the following instructions while they keep using
 * the window (at most USER_TRAP_BURST instructions, and the burst ends after
 * USER_TRAP_IDLE consecutive instructions without a window operand, at a
 * single-step flag, or at the first instruction no executor implements). A
 * REP string instruction retires at most USER_TRAP_ELEMENTS elements per
 * call and otherwise resumes as an interrupted REP.
 * true: tf now describes the state after the retired instructions; resume
 * the thread. false: deliver the exception tf names. That is the original
 * page fault when nothing retired (tf unchanged except the count/index
 * registers of string elements already retired, as the processor reports a
 * fault inside a REP), or the exception the executed instruction raised
 * instead, as the processor raises it: tf->vector 0 (#DE), 1 (#DB after a
 * single-stepped instruction, tf past it), 5 (#BR), 6 (#UD), 13 (#GP,
 * tf->err the selector), 16 (#MF, a pending x87 exception), 17 (#AC, Part
 * 12) or 19 (#XM). Part 12: true with result->stepped 1 when the thread
 * resumes in an armed copy (user_trap_step_finish completes it). A segment
 * base plus offset wraps at 4 GiB as the processor's linear address does. */
#define USER_TRAP_BURST 64u
#define USER_TRAP_IDLE 8u
#define USER_TRAP_ELEMENTS 1024u
CKM_EXPORT bool user_trap_execute(const struct uaddr *u, struct trap_frame *tf, uint32_t address,
                                  const struct user_trap_window *w, struct user_trap_result *result);

/* fx-tdfxfin Part 12: the single-step executor's per-thread record. The
 * scratch is USER_TRAP_SCRATCH bytes of private read/write user memory (the
 * code page, then two data pages; CiukiOS paging has no execute-disable,
 * so readable is executable), owned by the thread and released with it: an
 * anonymous mapping, or in a Win32 space a locked allocation like the TEB
 * (proc/thread.c arch_user_step, which revalidates it before each use). */
#define USER_TRAP_SCRATCH 12288u
struct user_trap_step {
    uint32_t scratch;                /* user base, 0 before the first step */
    uint8_t armed;                   /* the copy runs under TF */
    uint8_t access;                  /* 1 load, 2 store, 3 read-modify-write */
    uint8_t far;                     /* 1 far JMP, 2 far CALL (o16: | 4) */
    uint8_t arpl;                    /* the store happens only with ZF set */
    uint32_t address, err;           /* the window fault: CR2 and the error code */
    uint32_t window;                 /* the window's base when armed */
    uint32_t linear, bytes;          /* the memory operand */
    uint32_t data;                   /* its copy in the scratch */
    uint32_t head, copy_head;        /* bytes before the tail: original, copy */
    uint32_t copy_eip;               /* where the copy runs */
    uint32_t hits;                   /* data breakpoints the operand's load hit */
    struct trap_frame frame;         /* the thread before the instruction */
    uint32_t hidden;                 /* user_trap_step_hide: the armed frame's EIP */
    /* the platform's identity of the scratch mapping (kernel: the address
     * space and the extent's generation; a scratch unmapped, replaced or
     * left behind by exec is never written) */
    const struct uaddr *space;
    uint64_t generation;
};
/* Completes the copy at its single-step #DB (tf: the #DB frame), with the
 * window the step was armed on (w: the driver's window for
 * user_trap_step_window(), NULL when that window is gone; a store into the
 * window then is not made and the original page fault is delivered).
 * true: resume from tf. false: deliver tf->vector (1: #DB, r->dr6 its DR6;
 * 14: the page fault at *cr2 with tf->err) from the frame in tf. */
CKM_EXPORT bool user_trap_step_finish(const struct uaddr *u, struct trap_frame *tf, const struct user_trap_window *w,
                                      struct user_trap_result *r, uint32_t *cr2);
/* The fault address the armed step was made for (the driver resolves its
 * window from it), or 0 when the current thread has no armed step. */
CKM_EXPORT uint32_t user_trap_step_window(void);
/* arch/trap.c: the current thread entered the kernel with an exception
 * other than its step's #DB that will be delivered: the copy is abandoned
 * and tf becomes the original instruction's frame (EIP, EFLAGS.TF, the
 * fault's RF), a fault on the scratch naming the window address in *cr2. */
bool user_trap_step_cancel(struct trap_frame *tf, uint32_t *cr2);
/* proc/signal.c, around every return to user mode: hide shows the frame as
 * the program's (the original instruction, its EFLAGS) while signals, APCs,
 * suspension and context reads look at it; show re-arms the copy only if
 * nothing changed that frame, else the step is dropped (the instruction
 * runs again later, from its own fault). */
bool user_trap_step_hide(struct trap_frame *tf);
void user_trap_step_show(struct trap_frame *tf);

/* Platform services of user_trap.c (arch/desc.c, core/fpu.c), for the
 * current task; the host tests supply their own. */
/* A user selector's base and byte limit as the processor would apply them:
 * GDT DPL3 present segments only (flat code/data, the native TLS and Win32
 * TEB segments), and its descriptor type (access bits 0-3) when type is
 * not NULL. Expand-down and LDT selectors are refused (-1). */
int arch_user_segment(uint16_t selector, uint32_t *base, uint32_t *limit, uint8_t *type);
/* SLDT, STR, SGDT, SIDT, SMSW (which 0-4) as CPL3 would store them on this
 * CPU (operand16: the instruction's 66 prefix); 0 when CPL3 would fault
 * (CR4.UMIP). */
int arch_user_system(unsigned which, bool operand16, uint8_t out[6]);
/* The task's FPU state detached from the hardware: the FXSAVE image (true)
 * or the 108-byte FNSAVE image (false, no FXSR); import installs an image of
 * the same layout. */
bool arch_user_fpu_export(uint8_t *image);
void arch_user_fpu_import(const uint8_t *image);
/* The x87 part as the 108-byte FNSAVE image (fpu_signal_export) and its
 * x87-only update (fpu_x87_import). */
void arch_user_x87_export(uint8_t *state);
void arch_user_x87_import(const uint8_t *state);
/* Bracket of an isolated evaluator: interrupts off, CR0.TS clear. */
uint32_t arch_user_fpu_enter(void);
void arch_user_fpu_leave(uint32_t token);
/* CR4.OSFXSR (bit 0), CR4.OSXMMEXCPT (bit 1) and CR4.OSXSAVE (bit 2) as the
 * task runs; the MXCSR bits FXRSTOR/LDMXCSR accept. */
unsigned arch_user_simd(void);
uint32_t arch_user_mxcsr_mask(void);
/* Part 12. The current thread's step record, created with its scratch on
 * first use when `create` (NULL: none, or it cannot be created). */
struct user_trap_step *arch_user_step(bool create);
/* CR0.AM: EFLAGS.AC enables alignment checks at CPL3. */
bool arch_user_alignment(void);
/* The data breakpoints the processor applies to this thread's user
 * accesses: DR7 (0 when none) and DR0-DR3 in address[]. */
uint32_t arch_user_breakpoints(uint32_t address[4]);
/* DR6 at a #DB (then cleared), and the DR6 a raised #DB reports. */
uint32_t arch_user_dr6_take(void);
void arch_user_dr6_report(uint32_t dr6);
#endif
