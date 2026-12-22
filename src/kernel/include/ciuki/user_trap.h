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
 * stops the instruction and the fault is delivered.
 * fx-tdfxfin Part 13 (review r1 finding 4): the Windows 98 model of a
 * returned device pointer is plain board memory, whose accesses never
 * fault while the program holds it. An operand callback therefore returns
 * an error only when the window itself is gone (no session or no device:
 * -ENODEV, -EACCES); an access the driver refuses by policy (outside the
 * buffer, an unsupported form: -EINVAL, -EOPNOTSUPP) or makes on a lost
 * session (-EPIPE) is retired by the callback (a store dropped, a load
 * reading 0), counted and reported by the driver's own status (Glide:
 * grLfbUnlock, drivers/video/voodoo/voodoo_owner.h
 * voodoo_owner_trap_operand). */
struct user_trap_window {
    uint32_t base, bytes;
    void *ctx;
    int (*operand)(void *ctx, uint32_t offset, unsigned bytes, bool store, uint32_t *value);
};
/* The access a copy of window bytes makes at `linear` with `left` bytes to
 * go: the rest of its aligned doubleword, a halfword before a lone byte
 * (the ascending pieces a 32-bit bus carries; the executor's wide operands
 * and an add-in's user_access copies split the same way, ciuki/
 * display_addin.h), and the number of such accesses for [linear, linear +
 * n) (fx-tdfxfin Part 14, review r2 finding 1: the bound uaddr.c applies
 * to a copy made under a preemption hold). */
static inline unsigned user_trap_piece(uint32_t linear, uint32_t left)
{
    unsigned k = 4u - (linear & 3u);
    if (k > left) k = (unsigned)left;
    if (k == 3u) k = (linear & 1u) ? 1u : 2u;
    return k;
}
static inline uint32_t user_trap_pieces(uint32_t linear, uint32_t n)
{
    uint32_t count = 0;
    while (n && (linear & 3u)) {           /* at most two: a byte, a halfword */
        unsigned k = user_trap_piece(linear, n);
        count++;
        linear += k;
        n -= k;
    }
    return count + n / 4u + (n % 4u == 3u ? 2u : n % 4u ? 1u : 0u);
}
/* fx-tdfxfin Part 14 (review r2 finding 2): a page of the faulting
 * process the executor could not access because it is not resident (see
 * user_trap_result.resolve), with the page-fault error code of the access
 * (bit 0 present, bit 1 write, bit 2 user; Intel SDM Vol. 3A 4.7). */
struct user_trap_page {
    uint32_t address, err;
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
    /* Part 13 (review r1 finding 8c): when false with tf->vector 14, the
     * page fault's linear address: the window address, or the ordinary
     * access of the instruction that faulted (tf->err then its error
     * code), as the processor reports a fault on a later element of a
     * REP string or on the other operand. */
    uint32_t cr2;
    /* Part 14 (review r2 finding 2): when false with tf->vector 14, the
     * page an access of the instruction could not reach because it is not
     * resident (address 0: none). Every access runs under the board's
     * lock, a preemption hold, where the address space refuses to page in
     * (proc/uaddr.c resolve_page: demand-zero, copy-on-write, swap-in,
     * Win32 view pages). The kernel resolves it after the board's lock is
     * released, as its own page fault would (arch/trap.c: ua_fault, then
     * the Win32 view fault), and resumes the thread from tf: the processor
     * runs the instruction again, faults on the window again, and the
     * executor finds the page resident (a REP string keeps the elements it
     * retired, as an interrupted REP). Each retry is a new ring-3 fault.
     * An ordinary operand names its own fault here ({cr2, tf->err}, the
     * exact page that failed: ua_user_read_at/ua_user_write_at); a page of
     * the single-step scratch names that page (error code write) while cr2
     * stays the window fault. When the page cannot be resolved, the page
     * fault tf and cr2 name is delivered as before. Part 15 (review r3
     * finding 1): user_trap_step_finish reports a page its completion
     * needs the same way (see there); a store's ordinary part is checked
     * resident before its window part is made (ua_user_write_ready), so a
     * retried instruction never repeats a window store. */
    struct user_trap_page resolve;
};
/* The instruction at tf->eip faulted at `address` inside w. Executes it and
 * then a bounded burst of the following instructions while they keep using
 * the window (at most USER_TRAP_BURST instructions, and the burst ends after
 * USER_TRAP_IDLE consecutive instructions without a window operand, at a
 * single-step flag, or at the first instruction no executor implements).
 * Part 13 (review r1 finding 3): the whole call makes at most
 * USER_TRAP_ELEMENTS window operands. Each instruction uses its window
 * operands, at least one (a string: at least its elements); a later
 * instruction whose operands do not fit is not executed and the burst
 * ends there (the processor executes it natively and faults again); the
 * multi-store forms MASKMOVQ/MASKMOVDQU (at most 9 window operands) and
 * FXSAVE without CR4.OSFXSR never run as a later instruction, so no budget
 * check can stop them between two stores (review r4 finding 1); a REP
 * string retires the elements that fit and resumes as an interrupted REP.
 * Only the fault's own instruction may exceed the budget, by its own
 * operands: an extended-executor form is indivisible. Part 14 (review r2
 * finding 3; lead decision of 2026-12-21: the exception is accepted) counts
 * them from the executors: FXSAVE/FXRSTOR use bytes 0-287 of the image in
 * protected mode (SDM Vol. 2A FXSAVE, Table 3-53), 16-byte aligned or #GP,
 * so 72 doubleword operands (FXSAVE without CR4.OSFXSR 24 + 128 bytes, 38);
 * FNSAVE/FRSTOR 108 bytes, 27 operands aligned and at most 29 misaligned
 * (a byte and a halfword at each unaligned edge); FSTENV/FLDENV 28 bytes,
 * 7 to 9; CMPXCHG8B, BOUND and far pointers (6 or 8 bytes) 2 to 4; MOVDQU
 * and the single-step copies (at most 16 bytes) 4 to 6; the emulator's
 * forms make at most 4. USER_TRAP_INDIVISIBLE is the largest, 72. A later
 * instruction never stores to ordinary memory (review r1 finding 6).
 * Every access runs with the board's lock held and the kernel does not
 * preempt it, so no voluntary preemption point is taken inside a call
 * (docs/design/execution-abi.md: one point per 1 ms, 5 ms limit); a page
 * the call needs and finds not resident is resolved after it
 * (user_trap_result.resolve, Part 14).
 * true: tf now describes the state after the retired instructions; resume
 * the thread. false: deliver the exception tf names. That is the original
 * page fault when nothing retired (tf unchanged except the count/index
 * registers of string elements already retired, as the processor reports a
 * fault inside a REP), or the exception the executed instruction raised
 * instead, as the processor raises it: tf->vector 0 (#DE), 1 (#DB after a
 * single-stepped instruction, tf past it), 5 (#BR), 6 (#UD), 11 (#NP) and
 * 12 (#SS) of a segment load (Part 13, tf->err the selector), 13 (#GP,
 * tf->err the selector), 16 (#MF, a pending x87 exception), 17 (#AC, Part
 * 12) or 19 (#XM). Part 12: true with result->stepped 1 when the thread
 * resumes in an armed copy (user_trap_step_finish completes it). A segment
 * base plus offset wraps at 4 GiB as the processor's linear address does. */
#define USER_TRAP_BURST 64u
#define USER_TRAP_IDLE 8u
/* The bound (Part 13, review r1 finding 3). A window operand of a Voodoo
 * board costs at most USER_TRAP_OPERAND_CYCLES uncached PCI cycles
 * (configuration, register and LFB), counted from drivers/video/voodoo/
 * voodoo_owner.c with every status poll answered at its earliest sample
 * (sst1InitIdle: three idle reads per die). The worst case is a Voodoo2
 * SLI pair; tests/host/voodoo_binding_test.c paired_binding counts each
 * PCI transaction of the binding on the chip model, which reports busy for
 * a few reads after every command (so its idle rounds are no shorter):
 *   store (lfb_store), measured 58: ring_idle 15 (NOP packet write 1,
 *     both CMDFIFO read pointers 2, sst1InitIdleNoNOP 6 per round on the
 *     two dies, two rounds), voodoo_lfb_lock 12 (per die fbiInit7 read,
 *     read, write and sst1InitIdle 3), room 2 (both dies' FIFO free),
 *     one LFB data phase 1, voodoo_lfb_unlock 28; plus the paths that
 *     run did not take: a ring wrap 5 (two pointer polls and the JMP
 *     write), a second room poll 2 and a second data phase 1 (an operand
 *     crossing a doubleword): 58 + 5 + 2 + 1 = 66;
 *   load (lfb_load): Voodoo2 SLI measured 10 (ring_idle 9, data 1) + wrap
 *     5 + a second die's data phase 1 = 16; Voodoo Graphics SLI measured
 *     35 on a slave scanline (sst1InitIdle with two PCI-owner switches of
 *     4 configuration cycles 20, the owner switch around the data phase
 *     15) + the master's data phase of a scanline-crossing operand 1 = 36;
 *   a Voodoo Graphics SLI store measured 17 (room with two owner
 *     switches 16, data 1), 34 crossing a doubleword.
 * A poll that waits for the board is bounded by VOODOO_WAIT_US instead
 * (the board is still drawing; Glide waits there without bound). A refused
 * operand retires before any PCI cycle (0). At 1 us per uncached PCI read
 * (the 1998 desktop baseline's 33 MHz PCI with target latency), a call's
 * budgeted operands cost USER_TRAP_ELEMENTS * USER_TRAP_OPERAND_CYCLES =
 * 15 * 66 = 990 us <= 1 ms, and 15 <= 256 operands. Part 14 (review r2
 * finding 3, the lead's accepted exception): the fault's own indivisible
 * instruction is bounded by USER_TRAP_INDIVISIBLE instead, FXSAVE/FXRSTOR
 * 72 * 66 = 4,752 us (FNSAVE/FRSTOR at most 29 * 66 = 1,914 us), within
 * the 5 ms limit of a kernel stretch without a preemption point
 * (docs/design/execution-abi.md, "one point per 1 ms (5 ms limit)"); no
 * Glide program saves FPU state into the linear frame buffer. */
#define USER_TRAP_OPERAND_CYCLES 66u
#define USER_TRAP_ELEMENTS 15u
#define USER_TRAP_INDIVISIBLE 72u
_Static_assert(USER_TRAP_ELEMENTS * USER_TRAP_OPERAND_CYCLES <= 1000u && USER_TRAP_ELEMENTS <= 256u,
               "a call's budgeted operands stay within 1 ms of PCI cycles");
_Static_assert(USER_TRAP_INDIVISIBLE * USER_TRAP_OPERAND_CYCLES <= 5000u,
               "the fault's own FXSAVE/FXRSTOR (72 operands) stays within the 5 ms kernel limit");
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
 * 14: the page fault at *cr2 with tf->err) from the frame in tf.
 * fx-tdfxfin Part 15 (review r3 finding 1): the completion runs under the
 * board's lock too. A page it needs that is not resident there (the
 * scratch data page or a far CALL's stack reclaimed while the #DB waited
 * for the lock; the ordinary head or tail of a store straddling the
 * window, never touched by the native step) undoes the copy: false with
 * tf the original instruction's frame (EIP at it, the program's TF),
 * vector 14, and r->resolve the page with its access's error code. The
 * kernel resolves it after the lock (arch/trap.c ua_fault) and resumes
 * from tf, so the instruction faults on the window again and is executed
 * anew; no window byte was stored before the undo. When the page cannot be
 * resolved, the fault in tf and *cr2 is delivered: at the ordinary page
 * for a store's head or tail and for the stack, at the window (the
 * original fault) for the scratch. Each retry is a new ring-3 fault; no
 * retry limit is kept (lead decision 2 of Part 14). */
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
/* Part 13 (review r1 finding 7): arch/trap.c, a system call (int 0x80) of
 * a thread whose step is armed (the copy was rewritten into one): the step
 * is dropped unfinished and the frame's EFLAGS.TF becomes the program's
 * own, so no single step is left set after the call. */
void user_trap_step_drop(struct trap_frame *tf);

/* Platform services of user_trap.c (arch/desc.c, core/fpu.c), for the
 * current task; the host tests supply their own. */
/* A user selector's base and byte limit as the processor would apply them:
 * GDT DPL3 segments only (flat code/data, the native TLS and Win32 TEB
 * segments), and its descriptor type (access bits 0-3) when type is not
 * NULL. Expand-down and LDT selectors are refused (-1). Part 13 (review r1
 * finding 8): the selector's RPL is the caller's check (a data segment
 * accepts any RPL at CPL 3, SS only RPL 3: Intel SDM Vol. 3A 5.7, Vol. 2
 * MOV); a descriptor that is not present answers -2 with its base, limit
 * and type filled (#NP, #SS for SS). */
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
