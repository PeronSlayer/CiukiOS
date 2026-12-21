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
 * FXSAVE/FXRSTOR, LDMXCSR/STMXCSR, CLFLUSH) on the thread's FPU image.
 * An instruction none of them implements (the MMX/SSE/3DNow! arithmetic
 * with a memory operand in the window, the SSSE3 and later extensions) is
 * not executed: the original fault is delivered.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_USER_TRAP_H
#define CIUKI_USER_TRAP_H
#include <stdbool.h>
#include <stdint.h>
#include <ciuki/ckm_export.h>

struct uaddr;
struct trap_frame;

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
 * tf->err the selector), 16 (#MF, a pending x87 exception) or 19 (#XM). */
#define USER_TRAP_BURST 64u
#define USER_TRAP_IDLE 8u
#define USER_TRAP_ELEMENTS 1024u
CKM_EXPORT bool user_trap_execute(const struct uaddr *u, struct trap_frame *tf, uint32_t address,
                                  const struct user_trap_window *w, struct user_trap_result *result);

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
/* CR4.OSFXSR (bit 0) and CR4.OSXMMEXCPT (bit 1) as the task runs; the MXCSR
 * bits FXRSTOR/LDMXCSR accept. */
unsigned arch_user_simd(void);
uint32_t arch_user_mxcsr_mask(void);
#endif
