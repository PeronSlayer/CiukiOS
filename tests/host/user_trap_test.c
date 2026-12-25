/* SPDX-License-Identifier: GPL-2.0-only
 * fx-tdfxfin Part 11: vm/user_trap.c against the processor. Every case is
 * one instruction with a memory operand in area A, run twice from the same
 * state: natively with A in ordinary memory, and with A in a PROT_NONE
 * window whose bytes live in a device buffer reached only through the
 * operand callback, so every access faults and the kernel executor
 * (through tests/host/user_trap_host.c, the kernel's trap path) executes
 * it. The two runs must agree on the general registers, the defined
 * flags, the whole FXSAVE image (x87 stack, tags, status, control, FIP,
 * FOP, FDP rebased, MXCSR, MMX and XMM registers), both memory areas and
 * the exception the instruction raised (vector). Window operands are
 * logged: an operand of 1, 2 or 4 bytes reaches the callback with that
 * width at its own offset, a wider one in ascending dword pieces.
 * Area B is ordinary memory in both runs (the other side of MOVS, the
 * FXSAVE source of FXRSTOR, ...). Instructions no executor implements are
 * listed as such: the trapped run reports vector 14 (fault delivered).
 * Part 12: the forms the single-step executor runs (a copy of the
 * instruction on the processor, operand in the scratch page, TF) are
 * compared the same way, and expected to go through it (STEP); EFLAGS.AC
 * cases compare #AC (vector 17) with the processor's; data breakpoints
 * compare a perf_event hardware breakpoint (native) with the executor's
 * DR0-DR3 emulation (trapped): the #DB's count, EIP and registers, then
 * the final state; the program's own single step (TF) likewise. The
 * return-path hide/show, the copy's encoding for forms this processor
 * lacks (3DNow!, MOVDIRI) and the CR4.OSXSAVE-clear #UD of the XSAVE
 * family are unit checks. */
#define _GNU_SOURCE
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <cpuid.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <linux/perf_event.h>
#include <linux/hw_breakpoint.h>
#include <asm/ldt.h>
#include "user_trap_host.h"

void user_trap_host_fpu(uint8_t *fsave, uint8_t *fx, uint8_t *xsave_header);

static int failures, cases;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

struct state {
    uint32_t eax, ebx, ecx, edx, esi, edi, ebp, eflags;
    uint8_t fx[512] __attribute__((aligned(16)));
};
_Static_assert(__builtin_offsetof(struct state, fx) == 32, "trampoline layout");
void user_trap_run(struct state *s);
void (*user_trap_target)(void);
/* fxrstor the state, load the registers and flags, call the snippet, store
 * them back and fxsave. */
__asm__(".text\n.globl user_trap_run\nuser_trap_run:\n"
        "pushl %ebp\npushl %ebx\npushl %esi\npushl %edi\n"
        "movl 20(%esp), %eax\npushl %eax\n"
        "fxrstor 32(%eax)\npushl 28(%eax)\npopfl\n"
        "movl 4(%eax), %ebx\nmovl 8(%eax), %ecx\nmovl 12(%eax), %edx\nmovl 16(%eax), %esi\n"
        "movl 20(%eax), %edi\nmovl 24(%eax), %ebp\nmovl 0(%eax), %eax\n"
        "call *user_trap_target\n"
        "pushfl\npushl %eax\nmovl 8(%esp), %eax\npopl 0(%eax)\npopl 28(%eax)\n"
        "movl %ebx, 4(%eax)\nmovl %ecx, 8(%eax)\nmovl %edx, 12(%eax)\nmovl %esi, 16(%eax)\n"
        "movl %edi, 20(%eax)\nmovl %ebp, 24(%eax)\n"
        "pushfl\nandl $0xfffbffff, (%esp)\npopfl\n"        /* EFLAGS.AC off for the C code */
        "fxsave 32(%eax)\n"
        "addl $4, %esp\npopl %edi\npopl %esi\npopl %ebx\npopl %ebp\nret\n");

/* area use: ESI/EDI point into A or B; Part 12: AC sets EFLAGS.AC, REC
 * compares the frame of a fault outside the window (EIP, ESP, the dword at
 * ESP), MXZ unmasks #XM divide-by-zero, EDI1 misaligns EDI by one, NOXS
 * reports CR4.OSXSAVE clear to the trapped run, STEP expects the
 * single-step executor */
enum { SA = 1, SB = 2, DA = 4, DB = 8, AC = 16, REC = 32, MXZ = 64, EDI1 = 128, NOXS = 256, STEP = 512, WIDE = 1024,
       EDI7 = 2048 };
/* Part 13: WIDE, one indivisible instruction above the call's operand
 * budget (FXSAVE/FXRSTOR); EDI7 moves EDI 0x700 bytes up (window to
 * window copies) */
#define F_ALL 0x8d5u                       /* OF SF ZF AF PF CF */
struct tcase { const char *name; void (*snippet)(void); unsigned areas; uint32_t flags; uint32_t eax, ebx, ecx, edx;
               unsigned feature; int window_vector; };
enum { NONE, MMX, SSE, SSE2, SSE3, POPCNT, BMI1, ABM, SSSE3, SSE41, SSE42, SSE4A, AES, PCLMUL, SHA, GFNI, MOVBE,
       ADX, BMI2, CLWB, CLFLUSHOPT, XSAVE, XSAVEOPT, XSAVEC, XSAVES, LDT };

#define SNIP(n, text) void snip_##n(void); __asm__(".text\nsnip_" #n ":\n" text "\nret\n");
SNIP(ld32, "movl 0x10(%esi), %eax")
SNIP(ld16, "movw 0x12(%esi), %ax")
SNIP(ld8, "movb 0x13(%esi), %al")
SNIP(ldzx_mis, "movzwl 0x11(%esi), %eax")
SNIP(ld32_cross, "movl 0x1e(%esi), %ecx")
SNIP(ldsx8, "movsbl 0x15(%esi), %ecx")
SNIP(st32_mis, "movl %ebx, 0x22(%esi)")
SNIP(st16_mis, "movw %bx, 0x23(%esi)")
SNIP(st8, "movb %bl, 0x27(%esi)")
SNIP(add_rmw, "addl %ebx, 0x10(%esi)")
SNIP(sub16_imm, "subw $5, 0x12(%esi)")
SNIP(inc, "incl 0x14(%esi)")
SNIP(not32, "notl 0x18(%esi)")
SNIP(neg8, "negb 0x11(%esi)")
SNIP(xor_load, "xorl 0x10(%esi), %ecx")
SNIP(cmp_mem, "cmpl %ebx, 0x10(%esi)")
SNIP(test_imm, "testl $0x80, 0x14(%esi)")
SNIP(shl3, "shll $3, 0x10(%esi)")
SNIP(rcl1, "rcll $1, 0x14(%esi)")
SNIP(imul, "imull 0x10(%esi), %ecx")
SNIP(mul, "mull 0x14(%esi)")
SNIP(div, "divl 0x18(%esi)")
SNIP(div0, "divl 0x40(%esi)")
SNIP(xchg, "xchgl %eax, 0x10(%esi)")
SNIP(movs_from, "rep movsl")
SNIP(movs_to, "rep movsl")
SNIP(stos, "rep stosl")
SNIP(lodsw, "lodsw")
SNIP(cmpsb, "repe cmpsb")
SNIP(scasl, "scasl")
SNIP(lock_add, "lock addl %ebx, 0x10(%esi)")
SNIP(lock_xadd, "lock xaddl %ecx, 0x14(%esi)")
SNIP(cmpxchg_eq, "lock cmpxchgl %ecx, 0x10(%esi)")
SNIP(cmpxchg_ne, "cmpxchgl %ecx, 0x14(%esi)")
SNIP(cmpxchg8b, "lock cmpxchg8b 0x10(%esi)")
SNIP(cmov, "cmovnel 0x14(%esi), %ecx")
SNIP(bt_reg, "btl %ecx, 0x10(%esi)")
SNIP(bts_imm, "btsl $5, 0x12(%esi)")
SNIP(btr16, "btrw %cx, 0x10(%esi)")
SNIP(btc_neg, "btcl %ecx, 0x20(%esi)")
SNIP(shld, "shldl $4, %ebx, 0x10(%esi)")
SNIP(shrd_cl, "shrdl %cl, %ebx, 0x14(%esi)")
SNIP(bsf, "bsfl 0x14(%esi), %ecx")
SNIP(bsr, "bsrl 0x10(%esi), %ecx")
SNIP(popcnt, "popcntl 0x10(%esi), %ecx")
SNIP(tzcnt, "tzcntl 0x14(%esi), %ecx")
SNIP(lzcnt, "lzcntl 0x10(%esi), %ecx")
SNIP(movnti, "movnti %ebx, 0x24(%esi)")
SNIP(bound, ".byte 0x62, 0x4e, 0x30")      /* bound %ecx, 0x30(%esi) */
SNIP(flds, "flds 0x10(%esi)")
SNIP(fldl, "fldl 0x18(%esi)")
SNIP(fldt, "fldt 0x50(%esi)")
SNIP(fildl, "fildl 0x14(%esi)")
SNIP(filds, "filds 0x12(%esi)")
SNIP(fildll, "fildll 0x10(%esi)")
SNIP(fbld, "fbld 0x60(%esi)")
SNIP(fadds, "fadds 0x10(%esi)")
SNIP(fmull, "fmull 0x18(%esi)")
SNIP(fidivl, "fidivl 0x14(%esi)")
SNIP(fcomps, "fcomps 0x10(%esi)")
SNIP(fsts, "fsts 0x20(%esi)")
SNIP(fstpl, "fstpl 0x22(%esi)")
SNIP(fistpl, "fistpl 0x24(%esi)")
SNIP(fbstp, "fbstp 0x28(%esi)")
SNIP(fnstcw, "fnstcw 0x26(%esi)")
SNIP(fldcw, "fldcw 0x70(%esi)")
SNIP(fnstenv, "fnstenv 0x80(%esi)")
SNIP(fldenv, "fldenv 0x0(%esi)")
SNIP(movd_mm, "movd 0x10(%esi), %mm0")
SNIP(movq_mm, "movq 0x14(%esi), %mm1")
SNIP(movq_st, "movq %mm1, 0x22(%esi)")
SNIP(movups, "movups 0x13(%esi), %xmm0")
SNIP(movaps, "movaps 0x40(%esi), %xmm1")
SNIP(movaps_mis, "movaps 0x44(%esi), %xmm1")
SNIP(movdqu_st, "movdqu %xmm1, 0x31(%esi)")
SNIP(movss, "movss 0x14(%esi), %xmm2")
SNIP(movsd_st, "movsd %xmm1, 0x26(%esi)")
SNIP(movlps, "movlps 0x18(%esi), %xmm1")
SNIP(movhpd_st, "movhpd %xmm1, 0x28(%esi)")
SNIP(movntdq, "movntdq %xmm1, 0x60(%esi)")
SNIP(lddqu, "lddqu 0x15(%esi), %xmm3")
SNIP(movddup, "movddup 0x18(%esi), %xmm3")
SNIP(pinsrw, "pinsrw $2, 0x12(%esi), %mm0")
SNIP(ldmxcsr, "ldmxcsr 0x74(%esi)")
SNIP(stmxcsr, "stmxcsr 0x2a(%esi)")
SNIP(fxsave, "fxsave 0x200(%esi)")
SNIP(fxrstor, "fxrstor 0x200(%esi)")
SNIP(maskmovq, "maskmovq %mm1, %mm2")
SNIP(maskmovdqu, "maskmovdqu %xmm1, %xmm2")
SNIP(clflush, "clflush 0x40(%esi)")
SNIP(paddb_mem, "paddb 0x10(%esi), %mm0")
SNIP(addps_mem, "addps 0x40(%esi), %xmm1")

/* Part 13 (review r1 findings 3, 6, 8): long window loops, a burst
 * store into read-only memory, a segment load with RPL 0 */
SNIP(budget_stos, "rep stosl")
SNIP(budget_movs, "rep movsl")
SNIP(budget_loop, "1:\nmovl %eax, (%edi)\naddl $4, %edi\ndecl %ecx\njnz 1b")
SNIP(budget_copy, "1:\nmovl (%esi), %eax\nmovl %eax, (%edi)\naddl $4, %esi\naddl $4, %edi\ndecl %ecx\njnz 1b")
SNIP(budget_movq, "1:\nmovq %mm1, (%edi)\naddl $8, %edi\ndecl %ecx\njnz 1b")
SNIP(store_split, "movl %eax, 0x10(%esi)\nmovl %ebx, (%edi)")
SNIP(seg_rpl0, "movw 0xca(%esi), %es\nmovw %es, %cx\npushl %ds\npopl %es")
/* Part 15 (review r3 finding 2): a store straddling the window's first
 * byte (ESI at the window) */
SNIP(st32_head, "movl %eax, -2(%esi)")

/* Part 12: the single-step executor's forms */
void far_jmp_target(void);
void far_call_target(void);
__asm__(".text\nfar_jmp_target:\nret\nfar_call_target:\nlret\n");
SNIP(pmaddwd_mm, "pmaddwd 0x18(%esi), %mm1")
SNIP(punpcklbw_mm, "punpcklbw 0x14(%esi), %mm2")
SNIP(psllw_mm, "psllw 0x40(%esi), %mm1")
SNIP(pcmpgtd_mm, "pcmpgtd 0x1c(%esi), %mm2")
SNIP(packsswb_mm, "packsswb 0x10(%esi), %mm1")
SNIP(paddd_es, "paddd %es:0x10(%esi), %mm0")
SNIP(paddd_gs, "paddd %gs:(%ecx), %mm0\nxorl %ecx, %ecx")
SNIP(paddd_sib, "paddd 0x10(%esi,%ecx,4), %mm0")
/* DS an LDT data segment that is not flat (modify_ldt): the copy needs
 * the flat ES through a 26h override */
SNIP(paddd_ldt_ds, "pushl %ds\nmovw %dx, %ds\npaddd %es:0x10(%esi), %mm0\npopl %ds")
SNIP(mulss, "mulss 0x10(%esi), %xmm1")
SNIP(sqrtps, "sqrtps 0xd0(%esi), %xmm2")
SNIP(cmpltps, "cmpltps 0x40(%esi), %xmm1")
SNIP(shufps, "shufps $0x1b, 0xe0(%esi), %xmm1")
SNIP(unpcklps, "unpcklps 0x40(%esi), %xmm1")
SNIP(unpckhpd, "unpckhpd 0xd0(%esi), %xmm2")
SNIP(comiss, "comiss 0x10(%esi), %xmm1")
SNIP(ucomisd, "ucomisd 0x18(%esi), %xmm2")
SNIP(cvtpi2ps, "cvtpi2ps 0x18(%esi), %xmm1")
SNIP(cvttss2si, "cvttss2si 0x10(%esi), %ecx")
SNIP(cvtsi2ss, "cvtsi2ssl 0x14(%esi), %xmm1")
SNIP(andnps, "andnps 0x60(%esi), %xmm1")
SNIP(rsqrtps, "rsqrtps 0xd0(%esi), %xmm3")
SNIP(maxss, "maxss 0x14(%esi), %xmm2")
SNIP(pshufw, "pshufw $0x1b, 0x10(%esi), %mm1")
SNIP(pavgb_mm, "pavgb 0x18(%esi), %mm1")
SNIP(psadbw_mm, "psadbw 0x10(%esi), %mm2")
SNIP(divps_xm, "divps 0x40(%esi), %xmm1")
SNIP(addpd, "addpd 0x40(%esi), %xmm1")
SNIP(cvtdq2pd, "cvtdq2pd 0x14(%esi), %xmm1")
SNIP(pmuludq_x, "pmuludq 0xd0(%esi), %xmm2")
SNIP(paddq_mm, "paddq 0x18(%esi), %mm1")
SNIP(pshufd, "pshufd $0x4e, 0xe0(%esi), %xmm1")
SNIP(comisd, "comisd 0x18(%esi), %xmm1")
SNIP(cvttsd2si, "cvttsd2si 0x18(%esi), %ecx")
SNIP(cvtsd2ss, "cvtsd2ss 0x18(%esi), %xmm1")
SNIP(cvtps2pd, "cvtps2pd 0x10(%esi), %xmm1")
SNIP(cvttps2dq, "cvttps2dq 0xd0(%esi), %xmm1")
SNIP(cvtpd2pi, "cvtpd2pi 0x40(%esi), %mm1")
SNIP(cmplesd, "cmplesd 0x18(%esi), %xmm1")
SNIP(punpcklqdq, "punpcklqdq 0x40(%esi), %xmm1")
SNIP(psadbw_x, "psadbw 0xd0(%esi), %xmm1")
SNIP(psllq_x, "psllq 0x40(%esi), %xmm1")
SNIP(pcmpeqd_x, "pcmpeqd 0x60(%esi), %xmm1")
SNIP(packsswb_x, "packsswb 0xe0(%esi), %xmm2")
SNIP(haddps, "haddps 0x40(%esi), %xmm1")
SNIP(addsubpd, "addsubpd 0x60(%esi), %xmm1")
SNIP(hsubpd, "hsubpd 0xd0(%esi), %xmm2")
SNIP(pshufb_x, "pshufb 0x40(%esi), %xmm1")
SNIP(pshufb_mm, "pshufb 0x10(%esi), %mm1")
SNIP(phaddw, "phaddw 0xe0(%esi), %xmm1")
SNIP(pabsb_mm, "pabsb 0x18(%esi), %mm2")
SNIP(palignr, "palignr $3, 0xd0(%esi), %xmm1")
SNIP(pmulhrsw_mm, "pmulhrsw 0x10(%esi), %mm1")
SNIP(psignd, "psignd 0x60(%esi), %xmm2")
SNIP(pmovzxbw, "pmovzxbw 0x11(%esi), %xmm1")
SNIP(pmovsxbd, "pmovsxbd 0x13(%esi), %xmm1")
SNIP(pmovsxbq, "pmovsxbq 0x15(%esi), %xmm1")
SNIP(pmovzxwd, "pmovzxwd 0x12(%esi), %xmm1")
SNIP(pmovsxwq, "pmovsxwq 0x16(%esi), %xmm1")
SNIP(pmovzxdq, "pmovzxdq 0x18(%esi), %xmm1")
SNIP(ptest, "ptest 0x40(%esi), %xmm1")
SNIP(pmulld, "pmulld 0xd0(%esi), %xmm1")
SNIP(pminsd, "pminsd 0x60(%esi), %xmm2")
SNIP(blendps, "blendps $5, 0x40(%esi), %xmm1")
SNIP(blendvps, "blendvps %xmm0, 0x60(%esi), %xmm1")
SNIP(pblendvb, "pblendvb %xmm0, 0xd0(%esi), %xmm2")
SNIP(roundss, "roundss $1, 0x10(%esi), %xmm1")
SNIP(roundpd, "roundpd $0, 0x40(%esi), %xmm1")
SNIP(dpps, "dpps $0xf1, 0xe0(%esi), %xmm1")
SNIP(pinsrb, "pinsrb $3, 0x13(%esi), %xmm1")
SNIP(pinsrd, "pinsrd $1, 0x14(%esi), %xmm1")
SNIP(insertps, "insertps $0x10, 0x14(%esi), %xmm1")
SNIP(pextrb_st, "pextrb $5, %xmm1, 0x27(%esi)")
SNIP(pextrw_st, "pextrw $2, %xmm1, 0x23(%esi)")
SNIP(pextrd_st, "pextrd $1, %xmm1, 0x22(%esi)")
SNIP(extractps_st, "extractps $2, %xmm1, 0x26(%esi)")
SNIP(movntdqa, "movntdqa 0x40(%esi), %xmm1")
SNIP(mpsadbw, "mpsadbw $1, 0xd0(%esi), %xmm1")
SNIP(phminposuw, "phminposuw 0x60(%esi), %xmm1")
SNIP(packusdw, "packusdw 0x40(%esi), %xmm2")
SNIP(pcmpeqq, "pcmpeqq 0xe0(%esi), %xmm1")
SNIP(pmuldq, "pmuldq 0xd0(%esi), %xmm1")
SNIP(pcmpgtq, "pcmpgtq 0xd0(%esi), %xmm1")
SNIP(pcmpistri, "pcmpistri $0x0c, 0x40(%esi), %xmm1")
SNIP(pcmpestrm, "pcmpestrm $0x40, 0xe0(%esi), %xmm1")
SNIP(crc32b, "crc32b 0x13(%esi), %ecx")
SNIP(crc32w, "crc32w 0x12(%esi), %ecx")
SNIP(crc32l, "crc32l 0x10(%esi), %ecx")
SNIP(cvtt_base, "cvttss2si 0x10(%esi), %esi")
SNIP(movntss, "movntss %xmm1, 0x26(%esi)")
SNIP(movntsd, "movntsd %xmm1, 0x28(%esi)")
SNIP(aesenc, "aesenc 0x40(%esi), %xmm1")
SNIP(aesdeclast, "aesdeclast 0xd0(%esi), %xmm1")
SNIP(aesimc, "aesimc 0x60(%esi), %xmm2")
SNIP(aeskeygen, "aeskeygenassist $1, 0xe0(%esi), %xmm1")
SNIP(pclmul, "pclmulqdq $0x11, 0x40(%esi), %xmm1")
SNIP(sha1rnds4, "sha1rnds4 $1, 0x40(%esi), %xmm1")
SNIP(sha256rnds2, "sha256rnds2 %xmm0, 0xd0(%esi), %xmm1")
SNIP(sha1msg1, "sha1msg1 0x60(%esi), %xmm2")
SNIP(sha256msg2, "sha256msg2 0xe0(%esi), %xmm1")
SNIP(gf2p8mulb, "gf2p8mulb 0x40(%esi), %xmm1")
SNIP(gf2p8affine, "gf2p8affineqb $5, 0xd0(%esi), %xmm1")
SNIP(movbe_ld, "movbel 0x11(%esi), %ecx")
SNIP(movbe_ld16, "movbew 0x12(%esi), %cx")
SNIP(movbe_st, "movbel %ebx, 0x23(%esi)")
SNIP(movbe_st16, "movbew %bx, 0x25(%esi)")
SNIP(adcx, "adcxl 0x10(%esi), %ecx")
SNIP(adox, "adoxl 0x14(%esi), %ecx")
SNIP(andn, "andnl 0x10(%esi), %ebx, %ecx")
SNIP(andn_base, "andnl 0x10(%esi), %ebx, %esi")
SNIP(bextr, "bextrl %edx, 0x10(%esi), %ecx")
SNIP(blsi, "blsil 0x14(%esi), %ecx")
SNIP(blsr, "blsrl 0x10(%esi), %ecx")
SNIP(blsmsk, "blsmskl 0x18(%esi), %ecx")
SNIP(bzhi, "bzhil %edx, 0x10(%esi), %ecx")
SNIP(mulx, "mulxl 0x10(%esi), %ecx, %ebx")
SNIP(pdep, "pdepl 0x10(%esi), %ebx, %ecx")
SNIP(pext, "pextl 0x14(%esi), %ebx, %ecx")
SNIP(rorx, "rorxl $5, 0x10(%esi), %ecx")
SNIP(sarx, "sarxl %edx, 0x10(%esi), %ecx")
SNIP(shlx, "shlxl %edx, 0x14(%esi), %ecx")
SNIP(shrx, "shrxl %edx, 0x18(%esi), %ecx")
SNIP(ljmp, "ljmp *0xa0(%esi)")
SNIP(ljmp_null, "ljmp *0xb4(%esi)")
SNIP(lcall, "lcall *0xa8(%esi)")
SNIP(ljmp16, ".byte 0x66, 0xff, 0xae, 0xb0, 0, 0, 0")     /* ljmpw *0xb0(%esi): m16:16 */
SNIP(lcall16, ".byte 0x66, 0xff, 0x9e, 0xb0, 0, 0, 0")    /* lcallw *0xb0(%esi): m16:16 */
SNIP(verr, "verr 0xc0(%esi)")
SNIP(verw, "verw 0xc2(%esi)")
SNIP(lar, "larl 0xc0(%esi), %ecx")
SNIP(lar_null, "larl 0xc6(%esi), %ecx")
SNIP(lsl, "lsll 0xc2(%esi), %ecx")
SNIP(lsl_gs, "lsll 0xc4(%esi), %ecx")
SNIP(arpl_adjust, "arpl %cx, 0xc8(%esi)")
SNIP(arpl_keep, "arpl %cx, 0xc0(%esi)")
SNIP(lldt, "lldt 0xc0(%esi)")
SNIP(ltr, "ltr 0xc0(%esi)")
SNIP(lgdt, "lgdtl 0xa0(%esi)")
SNIP(lidt, "lidtl 0xa0(%esi)")
SNIP(lmsw, "lmsw 0xc0(%esi)")
SNIP(clwb, "clwb 0x40(%esi)")
SNIP(clflushopt, "clflushopt 0x40(%esi)")
SNIP(xsave, "xsave 0x200(%esi)")
SNIP(xrstor, "xrstor 0x200(%esi)")
SNIP(xsaveopt, "xsaveopt 0x200(%esi)")
SNIP(xsavec, "xsavec 0x200(%esi)")
SNIP(xsaves, "xsaves 0x200(%esi)")
SNIP(xrstors, "xrstors 0x200(%esi)")
SNIP(movs_ac, "movsl")
SNIP(push_ac, "subl $2, %esp\npushl 0x10(%esi)\naddl $6, %esp")
SNIP(lcall_ac, "subl $2, %esp\nlcall *0xa8(%esi)\naddl $2, %esp")
SNIP(lar_ac, "larl 0xc1(%esi), %ecx")
SNIP(paddd_ac, "paddd 0x10(%esi), %mm0")
SNIP(paddq_ac_mis, "paddq 0x11(%esi), %mm0")
SNIP(ld32_ac, "movl 0x10(%esi), %eax")
SNIP(rep_movs_ac, "rep movsl")

static const struct tcase table[] = {
    {"mov load 32", snip_ld32, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"mov load 16", snip_ld16, SA, 0, 0x11111111, 0, 0, 0, NONE, -1},
    {"mov load 8", snip_ld8, SA, 0, 0x22222222, 0, 0, 0, NONE, -1},
    {"movzx misaligned", snip_ldzx_mis, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"mov load crossing dword", snip_ld32_cross, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"movsx byte", snip_ldsx8, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"mov store misaligned 32", snip_st32_mis, SA, 0, 0, 0xa1b2c3d4, 0, 0, NONE, -1},
    {"mov store misaligned 16", snip_st16_mis, SA, 0, 0, 0xa1b2c3d4, 0, 0, NONE, -1},
    {"mov store 8", snip_st8, SA, 0, 0, 0xa1b2c3d4, 0, 0, NONE, -1},
    {"add rmw", snip_add_rmw, SA, F_ALL, 0, 0x80000001, 0, 0, NONE, -1},
    {"sub16 imm", snip_sub16_imm, SA, F_ALL, 0, 0, 0, 0, NONE, -1},
    {"inc", snip_inc, SA, F_ALL & ~1u, 0, 0, 0, 0, NONE, -1},
    {"not", snip_not32, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"neg8", snip_neg8, SA, F_ALL, 0, 0, 0, 0, NONE, -1},
    {"xor load", snip_xor_load, SA, F_ALL & ~0x10u, 0, 0, 0x5a5a5a5a, 0, NONE, -1},
    {"cmp", snip_cmp_mem, SA, F_ALL, 0, 0x03020100, 0, 0, NONE, -1},
    {"test imm", snip_test_imm, SA, F_ALL & ~0x10u, 0, 0, 0, 0, NONE, -1},
    {"shl 3", snip_shl3, SA, F_ALL & ~0x810u, 0, 0, 0, 0, NONE, -1},
    {"rcl 1", snip_rcl1, SA, 0x801u, 0, 0, 0, 0, NONE, -1},
    {"imul", snip_imul, SA, 0x801u, 0, 0, 7, 0, NONE, -1},
    {"mul", snip_mul, SA, 0x801u, 0x12345678, 0, 0, 0, NONE, -1},
    {"div", snip_div, SA, 0, 0x12345678, 0, 0, 3, NONE, -1},
    {"div by zero", snip_div0, SA, 0, 1, 0, 0, 0, NONE, -1},
    {"xchg", snip_xchg, SA, 0, 0xcafef00d, 0, 0, 0, NONE, -1},
    {"rep movsd from window", snip_movs_from, SA | DB, 0, 0, 0, 9, 0, NONE, -1},
    {"rep movsd to window", snip_movs_to, SB | DA, 0, 0, 0, 9, 0, NONE, -1},
    {"rep stosd", snip_stos, DA, 0, 0x01020304, 0, 7, 0, NONE, -1},
    /* Part 13 (review r1 finding 3): every call within USER_TRAP_ELEMENTS
     * window operands; the loops resume natively and fault again */
    {"budget: rep stosd 900", snip_budget_stos, DA, 0, 0x01020304, 0, 900, 0, NONE, -1},
    {"budget: rep movsd window to window", snip_budget_movs, SA | DA | EDI7, 0, 0, 0, 400, 0, NONE, -1},
    {"budget: store loop", snip_budget_loop, DA, F_ALL, 0x0a0b0c0d, 0, 600, 0, NONE, -1},
    {"budget: copy loop window to window", snip_budget_copy, SA | DA | EDI7, F_ALL, 0, 0, 400, 0, NONE, -1},
    {"budget: movq loop", snip_budget_movq, DA, F_ALL, 0, 0, 300, 0, MMX, -1},
    /* Part 13 (review r1 finding 8a): a DPL 3 data selector with RPL 0 */
    {"mov es, RPL 0 selector", snip_seg_rpl0, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"lodsw", snip_lodsw, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"repe cmpsb", snip_cmpsb, SA | DB, F_ALL, 0, 0, 12, 0, NONE, -1},
    {"scasd", snip_scasl, DA, F_ALL, 0x03020100, 0, 0, 0, NONE, -1},
    {"lock add", snip_lock_add, SA, F_ALL, 0, 0x7fffffff, 0, 0, NONE, -1},
    {"lock xadd", snip_lock_xadd, SA, F_ALL, 0, 0, 0x10203040, 0, NONE, -1},
    {"lock cmpxchg equal", snip_cmpxchg_eq, SA, F_ALL, 0x13121110, 0, 0xdeadbeef, 0, NONE, -1},
    {"cmpxchg not equal", snip_cmpxchg_ne, SA, F_ALL, 0x1, 0, 0xdeadbeef, 0, NONE, -1},
    {"lock cmpxchg8b", snip_cmpxchg8b, SA, 0x40u, 0x13121110, 0x11112222, 0x33334444, 0x17161514, NONE, -1},
    {"cmovne", snip_cmov, SA, 0, 0, 0, 0x99, 0, NONE, -1},
    {"bt reg offset", snip_bt_reg, SA, 1u, 0, 0, 37, 0, NONE, -1},
    {"bts imm", snip_bts_imm, SA, 1u, 0, 0, 0, 0, NONE, -1},
    {"btr16 reg", snip_btr16, SA, 1u, 0, 0, 0x13, 0, NONE, -1},
    {"btc negative offset", snip_btc_neg, SA, 1u, 0, 0, (uint32_t)-70, 0, NONE, -1},
    {"shld imm", snip_shld, SA, F_ALL & ~0x810u, 0, 0x89abcdef, 0, 0, NONE, -1},
    {"shrd cl", snip_shrd_cl, SA, F_ALL & ~0x810u, 0, 0x89abcdef, 7, 0, NONE, -1},
    {"bsf", snip_bsf, SA, 0x40u, 0, 0, 0, 0, NONE, -1},
    {"bsr", snip_bsr, SA, 0x40u, 0, 0, 0, 0, NONE, -1},
    {"popcnt", snip_popcnt, SA, F_ALL, 0, 0, 0, 0, POPCNT, -1},
    {"tzcnt", snip_tzcnt, SA, 0x41u, 0, 0, 0, 0, BMI1, -1},
    {"lzcnt", snip_lzcnt, SA, 0x41u, 0, 0, 0, 0, ABM, -1},
    {"movnti", snip_movnti, SA, 0, 0, 0x0badf00d, 0, 0, SSE2, -1},
    {"bound in range", snip_bound, SA, 0, 0, 0, 0x150, 0, NONE, -1},
    {"fld m32", snip_flds, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"fld m64", snip_fldl, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"fld m80", snip_fldt, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"fild m32", snip_fildl, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"fild m16", snip_filds, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"fild m64", snip_fildll, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"fbld", snip_fbld, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"fadd m32", snip_fadds, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"fmul m64", snip_fmull, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"fidiv m32", snip_fidivl, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"fcomp m32", snip_fcomps, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"fst m32", snip_fsts, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"fstp m64 misaligned", snip_fstpl, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"fistp m32", snip_fistpl, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"fbstp", snip_fbstp, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"fnstcw", snip_fnstcw, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"fldcw", snip_fldcw, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"fnstenv", snip_fnstenv, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"fldenv", snip_fldenv, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"movd mm load", snip_movd_mm, SA, 0, 0, 0, 0, 0, MMX, -1},
    {"movq mm load", snip_movq_mm, SA, 0, 0, 0, 0, 0, MMX, -1},
    {"movq mm store", snip_movq_st, SA, 0, 0, 0, 0, 0, MMX, -1},
    {"movups load misaligned", snip_movups, SA, 0, 0, 0, 0, 0, SSE, -1},
    {"movaps load", snip_movaps, SA, 0, 0, 0, 0, 0, SSE, -1},
    {"movaps misaligned #GP", snip_movaps_mis, SA, 0, 0, 0, 0, 0, SSE, -1},
    {"movdqu store", snip_movdqu_st, SA, 0, 0, 0, 0, 0, SSE2, -1},
    {"movss load", snip_movss, SA, 0, 0, 0, 0, 0, SSE, -1},
    {"movsd store", snip_movsd_st, SA, 0, 0, 0, 0, 0, SSE2, -1},
    {"movlps load", snip_movlps, SA, 0, 0, 0, 0, 0, SSE, -1},
    {"movhpd store", snip_movhpd_st, SA, 0, 0, 0, 0, 0, SSE2, -1},
    {"movntdq", snip_movntdq, SA, 0, 0, 0, 0, 0, SSE2, -1},
    {"lddqu", snip_lddqu, SA, 0, 0, 0, 0, 0, SSE3, -1},
    {"movddup", snip_movddup, SA, 0, 0, 0, 0, 0, SSE3, -1},
    {"pinsrw mm", snip_pinsrw, SA, 0, 0, 0, 0, 0, SSE, -1},
    {"ldmxcsr", snip_ldmxcsr, SA, 0, 0, 0, 0, 0, SSE, -1},
    {"stmxcsr", snip_stmxcsr, SA, 0, 0, 0, 0, 0, SSE, -1},
    {"fxsave", snip_fxsave, SA | WIDE, 0, 0, 0, 0, 0, SSE, -1},
    {"fxrstor", snip_fxrstor, SA | WIDE, 0, 0, 0, 0, 0, SSE, -1},
    {"maskmovq", snip_maskmovq, DA, 0, 0, 0, 0, 0, SSE, -1},
    {"maskmovdqu", snip_maskmovdqu, DA, 0, 0, 0, 0, 0, SSE2, -1},
    {"clflush", snip_clflush, SA, 0, 0, 0, 0, 0, SSE2, -1},
    /* Part 12: the single-step executor (a copy on the processor) */
    {"paddb mm, m64", snip_paddb_mem, SA | STEP, 0, 0, 0, 0, 0, MMX, -1},
    {"addps xmm, m128", snip_addps_mem, SA | STEP, 0, 0, 0, 0, 0, SSE, -1},
    {"pmaddwd mm", snip_pmaddwd_mm, SA | STEP, 0, 0, 0, 0, 0, MMX, -1},
    {"punpcklbw mm, m32", snip_punpcklbw_mm, SA | STEP, 0, 0, 0, 0, 0, MMX, -1},
    {"psllw mm, m64", snip_psllw_mm, SA | STEP, 0, 0, 0, 0, 0, MMX, -1},
    {"pcmpgtd mm", snip_pcmpgtd_mm, SA | STEP, 0, 0, 0, 0, 0, MMX, -1},
    {"packsswb mm", snip_packsswb_mm, SA | STEP, 0, 0, 0, 0, 0, MMX, -1},
    {"paddd es override", snip_paddd_es, SA | STEP, 0, 0, 0, 0, 0, MMX, -1},
    {"paddd gs-based", snip_paddd_gs, SA | STEP, 0, 0, 0, 0, 0, MMX, -1},
    {"paddd base+index*4", snip_paddd_sib, SA | STEP, 0, 0, 0, 2, 0, MMX, -1},
    {"paddd es, DS not flat (LDT)", snip_paddd_ldt_ds, SA | STEP, 0, 0, 0, 0, 7, LDT, -1},
    {"mulss m32", snip_mulss, SA | STEP, 0, 0, 0, 0, 0, SSE, -1},
    {"sqrtps", snip_sqrtps, SA | STEP, 0, 0, 0, 0, 0, SSE, -1},
    {"cmpltps", snip_cmpltps, SA | STEP, 0, 0, 0, 0, 0, SSE, -1},
    {"shufps imm", snip_shufps, SA | STEP, 0, 0, 0, 0, 0, SSE, -1},
    {"unpcklps", snip_unpcklps, SA | STEP, 0, 0, 0, 0, 0, SSE, -1},
    {"unpckhpd", snip_unpckhpd, SA | STEP, 0, 0, 0, 0, 0, SSE2, -1},
    {"comiss", snip_comiss, SA | STEP, F_ALL, 0, 0, 0, 0, SSE, -1},
    {"ucomisd", snip_ucomisd, SA | STEP, F_ALL, 0, 0, 0, 0, SSE2, -1},
    {"cvtpi2ps", snip_cvtpi2ps, SA | STEP, 0, 0, 0, 0, 0, SSE, -1},
    {"cvttss2si", snip_cvttss2si, SA | STEP, 0, 0, 0, 0, 0, SSE, -1},
    {"cvtsi2ss", snip_cvtsi2ss, SA | STEP, 0, 0, 0, 0, 0, SSE, -1},
    {"andnps", snip_andnps, SA | STEP, 0, 0, 0, 0, 0, SSE, -1},
    {"rsqrtps", snip_rsqrtps, SA | STEP, 0, 0, 0, 0, 0, SSE, -1},
    {"maxss", snip_maxss, SA | STEP, 0, 0, 0, 0, 0, SSE, -1},
    {"pshufw", snip_pshufw, SA | STEP, 0, 0, 0, 0, 0, SSE, -1},
    {"pavgb mm", snip_pavgb_mm, SA | STEP, 0, 0, 0, 0, 0, SSE, -1},
    {"psadbw mm", snip_psadbw_mm, SA | STEP, 0, 0, 0, 0, 0, SSE, -1},
    {"divps #XM from the copy", snip_divps_xm, SA | MXZ | STEP, 0, 0, 0, 0, 0, SSE, -1},
    {"addpd", snip_addpd, SA | STEP, 0, 0, 0, 0, 0, SSE2, -1},
    {"cvtdq2pd m64", snip_cvtdq2pd, SA | STEP, 0, 0, 0, 0, 0, SSE2, -1},
    {"pmuludq xmm", snip_pmuludq_x, SA | STEP, 0, 0, 0, 0, 0, SSE2, -1},
    {"paddq mm", snip_paddq_mm, SA | STEP, 0, 0, 0, 0, 0, SSE2, -1},
    {"pshufd imm", snip_pshufd, SA | STEP, 0, 0, 0, 0, 0, SSE2, -1},
    {"comisd", snip_comisd, SA | STEP, F_ALL, 0, 0, 0, 0, SSE2, -1},
    {"cvttsd2si", snip_cvttsd2si, SA | STEP, 0, 0, 0, 0, 0, SSE2, -1},
    {"cvtsd2ss", snip_cvtsd2ss, SA | STEP, 0, 0, 0, 0, 0, SSE2, -1},
    {"cvtps2pd m64", snip_cvtps2pd, SA | STEP, 0, 0, 0, 0, 0, SSE2, -1},
    {"cvttps2dq", snip_cvttps2dq, SA | STEP, 0, 0, 0, 0, 0, SSE2, -1},
    {"cvtpd2pi", snip_cvtpd2pi, SA | STEP, 0, 0, 0, 0, 0, SSE2, -1},
    {"cmplesd", snip_cmplesd, SA | STEP, 0, 0, 0, 0, 0, SSE2, -1},
    {"punpcklqdq", snip_punpcklqdq, SA | STEP, 0, 0, 0, 0, 0, SSE2, -1},
    {"psadbw xmm", snip_psadbw_x, SA | STEP, 0, 0, 0, 0, 0, SSE2, -1},
    {"psllq xmm, m128", snip_psllq_x, SA | STEP, 0, 0, 0, 0, 0, SSE2, -1},
    {"pcmpeqd xmm", snip_pcmpeqd_x, SA | STEP, 0, 0, 0, 0, 0, SSE2, -1},
    {"packsswb xmm", snip_packsswb_x, SA | STEP, 0, 0, 0, 0, 0, SSE2, -1},
    {"haddps", snip_haddps, SA | STEP, 0, 0, 0, 0, 0, SSE3, -1},
    {"addsubpd", snip_addsubpd, SA | STEP, 0, 0, 0, 0, 0, SSE3, -1},
    {"hsubpd", snip_hsubpd, SA | STEP, 0, 0, 0, 0, 0, SSE3, -1},
    {"pshufb xmm (0F 38)", snip_pshufb_x, SA | STEP, 0, 0, 0, 0, 0, SSSE3, -1},
    {"pshufb mm (0F 38)", snip_pshufb_mm, SA | STEP, 0, 0, 0, 0, 0, SSSE3, -1},
    {"phaddw", snip_phaddw, SA | STEP, 0, 0, 0, 0, 0, SSSE3, -1},
    {"pabsb mm", snip_pabsb_mm, SA | STEP, 0, 0, 0, 0, 0, SSSE3, -1},
    {"palignr (0F 3A)", snip_palignr, SA | STEP, 0, 0, 0, 0, 0, SSSE3, -1},
    {"pmulhrsw mm", snip_pmulhrsw_mm, SA | STEP, 0, 0, 0, 0, 0, SSSE3, -1},
    {"psignd", snip_psignd, SA | STEP, 0, 0, 0, 0, 0, SSSE3, -1},
    {"pmovzxbw m64", snip_pmovzxbw, SA | STEP, 0, 0, 0, 0, 0, SSE41, -1},
    {"pmovsxbd m32", snip_pmovsxbd, SA | STEP, 0, 0, 0, 0, 0, SSE41, -1},
    {"pmovsxbq m16", snip_pmovsxbq, SA | STEP, 0, 0, 0, 0, 0, SSE41, -1},
    {"pmovzxwd m64", snip_pmovzxwd, SA | STEP, 0, 0, 0, 0, 0, SSE41, -1},
    {"pmovsxwq m32", snip_pmovsxwq, SA | STEP, 0, 0, 0, 0, 0, SSE41, -1},
    {"pmovzxdq m64", snip_pmovzxdq, SA | STEP, 0, 0, 0, 0, 0, SSE41, -1},
    {"ptest", snip_ptest, SA | STEP, F_ALL, 0, 0, 0, 0, SSE41, -1},
    {"pmulld", snip_pmulld, SA | STEP, 0, 0, 0, 0, 0, SSE41, -1},
    {"pminsd", snip_pminsd, SA | STEP, 0, 0, 0, 0, 0, SSE41, -1},
    {"blendps imm", snip_blendps, SA | STEP, 0, 0, 0, 0, 0, SSE41, -1},
    {"blendvps (xmm0)", snip_blendvps, SA | STEP, 0, 0, 0, 0, 0, SSE41, -1},
    {"pblendvb (xmm0)", snip_pblendvb, SA | STEP, 0, 0, 0, 0, 0, SSE41, -1},
    {"roundss", snip_roundss, SA | STEP, 0, 0, 0, 0, 0, SSE41, -1},
    {"roundpd", snip_roundpd, SA | STEP, 0, 0, 0, 0, 0, SSE41, -1},
    {"dpps", snip_dpps, SA | STEP, 0, 0, 0, 0, 0, SSE41, -1},
    {"pinsrb m8", snip_pinsrb, SA | STEP, 0, 0, 0, 0, 0, SSE41, -1},
    {"pinsrd m32", snip_pinsrd, SA | STEP, 0, 0, 0, 0, 0, SSE41, -1},
    {"insertps m32", snip_insertps, SA | STEP, 0, 0, 0, 0, 0, SSE41, -1},
    {"pextrb m8 store", snip_pextrb_st, SA | STEP, 0, 0, 0, 0, 0, SSE41, -1},
    {"pextrw m16 store", snip_pextrw_st, SA | STEP, 0, 0, 0, 0, 0, SSE41, -1},
    {"pextrd m32 store misaligned", snip_pextrd_st, SA | STEP, 0, 0, 0, 0, 0, SSE41, -1},
    {"extractps m32 store", snip_extractps_st, SA | STEP, 0, 0, 0, 0, 0, SSE41, -1},
    {"movntdqa", snip_movntdqa, SA | STEP, 0, 0, 0, 0, 0, SSE41, -1},
    {"mpsadbw", snip_mpsadbw, SA | STEP, 0, 0, 0, 0, 0, SSE41, -1},
    {"phminposuw", snip_phminposuw, SA | STEP, 0, 0, 0, 0, 0, SSE41, -1},
    {"packusdw", snip_packusdw, SA | STEP, 0, 0, 0, 0, 0, SSE41, -1},
    {"pcmpeqq", snip_pcmpeqq, SA | STEP, 0, 0, 0, 0, 0, SSE41, -1},
    {"pmuldq", snip_pmuldq, SA | STEP, 0, 0, 0, 0, 0, SSE41, -1},
    {"pcmpgtq", snip_pcmpgtq, SA | STEP, 0, 0, 0, 0, 0, SSE42, -1},
    {"pcmpistri", snip_pcmpistri, SA | STEP, F_ALL, 0, 0, 0, 0, SSE42, -1},
    {"pcmpestrm", snip_pcmpestrm, SA | STEP, F_ALL, 5, 0, 0, 9, SSE42, -1},
    {"crc32 m8", snip_crc32b, SA | STEP, 0, 0, 0, 0x12345678, 0, SSE42, -1},
    {"crc32 m16", snip_crc32w, SA | STEP, 0, 0, 0, 0x12345678, 0, SSE42, -1},
    {"crc32 m32", snip_crc32l, SA | STEP, 0, 0, 0, 0x12345678, 0, SSE42, -1},
    {"cvttss2si base register is the destination", snip_cvtt_base, SA | STEP, 0, 0, 0, 0, 0, SSE, -1},
    {"movntss (SSE4a)", snip_movntss, SA | STEP, 0, 0, 0, 0, 0, SSE4A, -1},
    {"movntsd (SSE4a)", snip_movntsd, SA | STEP, 0, 0, 0, 0, 0, SSE4A, -1},
    {"aesenc", snip_aesenc, SA | STEP, 0, 0, 0, 0, 0, AES, -1},
    {"aesdeclast", snip_aesdeclast, SA | STEP, 0, 0, 0, 0, 0, AES, -1},
    {"aesimc", snip_aesimc, SA | STEP, 0, 0, 0, 0, 0, AES, -1},
    {"aeskeygenassist", snip_aeskeygen, SA | STEP, 0, 0, 0, 0, 0, AES, -1},
    {"pclmulqdq", snip_pclmul, SA | STEP, 0, 0, 0, 0, 0, PCLMUL, -1},
    {"sha1rnds4", snip_sha1rnds4, SA | STEP, 0, 0, 0, 0, 0, SHA, -1},
    {"sha256rnds2 (xmm0)", snip_sha256rnds2, SA | STEP, 0, 0, 0, 0, 0, SHA, -1},
    {"sha1msg1", snip_sha1msg1, SA | STEP, 0, 0, 0, 0, 0, SHA, -1},
    {"sha256msg2", snip_sha256msg2, SA | STEP, 0, 0, 0, 0, 0, SHA, -1},
    {"gf2p8mulb", snip_gf2p8mulb, SA | STEP, 0, 0, 0, 0, 0, GFNI, -1},
    {"gf2p8affineqb", snip_gf2p8affine, SA | STEP, 0, 0, 0, 0, 0, GFNI, -1},
    {"movbe load 32 misaligned", snip_movbe_ld, SA | STEP, 0, 0, 0, 0, 0, MOVBE, -1},
    {"movbe load 16", snip_movbe_ld16, SA | STEP, 0, 0, 0, 0x11112222, 0, MOVBE, -1},
    {"movbe store 32", snip_movbe_st, SA | STEP, 0, 0, 0xa1b2c3d4, 0, 0, MOVBE, -1},
    {"movbe store 16", snip_movbe_st16, SA | STEP, 0, 0, 0xa1b2c3d4, 0, 0, MOVBE, -1},
    {"adcx", snip_adcx, SA | STEP, F_ALL, 0, 0, 0x89abcdef, 0, ADX, -1},
    {"adox", snip_adox, SA | STEP, F_ALL, 0, 0, 0x89abcdef, 0, ADX, -1},
    {"andn (VEX)", snip_andn, SA | STEP, 0x8c1u, 0, 0x0f0f0f0f, 0, 0, BMI1, -1},
    {"andn destination is the base", snip_andn_base, SA | STEP, 0x8c1u, 0, 0x0f0f0f0f, 0, 0, BMI1, -1},
    {"bextr", snip_bextr, SA | STEP, 0x841u, 0, 0, 0, 0x0804, BMI1, -1},
    {"blsi", snip_blsi, SA | STEP, 0x8c1u, 0, 0, 0, 0, BMI1, -1},
    {"blsr", snip_blsr, SA | STEP, 0x8c1u, 0, 0, 0, 0, BMI1, -1},
    {"blsmsk", snip_blsmsk, SA | STEP, 0x8c1u, 0, 0, 0, 0, BMI1, -1},
    {"bzhi", snip_bzhi, SA | STEP, 0x8c1u, 0, 0, 0, 13, BMI2, -1},
    {"mulx", snip_mulx, SA | STEP, F_ALL, 0, 0, 0, 0x12345678, BMI2, -1},
    {"pdep", snip_pdep, SA | STEP, F_ALL, 0, 0x00ff00f0, 0, 0, BMI2, -1},
    {"pext", snip_pext, SA | STEP, F_ALL, 0, 0x0ff00ff0, 0, 0, BMI2, -1},
    {"rorx (0F 3A)", snip_rorx, SA | STEP, F_ALL, 0, 0, 0, 0, BMI2, -1},
    {"sarx", snip_sarx, SA | STEP, F_ALL, 0, 0, 0, 3, BMI2, -1},
    {"shlx", snip_shlx, SA | STEP, F_ALL, 0, 0, 0, 7, BMI2, -1},
    {"shrx", snip_shrx, SA | STEP, F_ALL, 0, 0, 0, 33, BMI2, -1},
    {"far jmp m16:32", snip_ljmp, SA | STEP, 0, 0, 0, 0, 0, NONE, -1},
    {"far call m16:32", snip_lcall, SA | STEP, 0, 0, 0, 0, 0, NONE, -1},
    {"far jmp null selector: #GP from the copy", snip_ljmp_null, SA | REC | STEP, 0, 0, 0, 0, 0, NONE, -1},
    {"far jmp m16:16 (o16)", snip_ljmp16, SA | REC | STEP, 0, 0, 0, 0, 0, NONE, -1},
    {"far call m16:16 (o16)", snip_lcall16, SA | REC | STEP, 0, 0, 0, 0, 0, NONE, -1},
    {"verr", snip_verr, SA | STEP, 0x40u, 0, 0, 0, 0, NONE, -1},
    {"verw (code segment)", snip_verw, SA | STEP, 0x40u, 0, 0, 0, 0, NONE, -1},
    {"lar", snip_lar, SA | STEP, 0x40u, 0, 0, 0x5a5a5a5a, 0, NONE, -1},
    {"lar null selector", snip_lar_null, SA | STEP, 0x40u, 0, 0, 0x5a5a5a5a, 0, NONE, -1},
    {"lsl", snip_lsl, SA | STEP, 0x40u, 0, 0, 0x5a5a5a5a, 0, NONE, -1},
    {"lsl gs", snip_lsl_gs, SA | STEP, 0x40u, 0, 0, 0x5a5a5a5a, 0, NONE, -1},
    {"arpl adjusts", snip_arpl_adjust, SA | STEP, 0x40u, 0, 0, 3, 0, NONE, -1},
    {"arpl keeps", snip_arpl_keep, SA | STEP, 0x40u, 0, 0, 0, 0, NONE, -1},
    {"lldt at CPL 3", snip_lldt, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"ltr at CPL 3", snip_ltr, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"lgdt at CPL 3", snip_lgdt, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"lidt at CPL 3", snip_lidt, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"lmsw at CPL 3", snip_lmsw, SA, 0, 0, 0, 0, 0, NONE, -1},
    {"clwb", snip_clwb, SA, 0, 0, 0, 0, 0, CLWB, -1},
    {"clflushopt", snip_clflushopt, SA, 0, 0, 0, 0, 0, CLFLUSHOPT, -1},
    /* EFLAGS.AC (CR0.AM set, CPL 3): #AC as the processor raises it */
    {"movsd AC misaligned destination", snip_movs_ac, SA | DB | EDI1 | AC, 0, 0, 0, 0, 0, NONE, -1},
    {"rep movsd AC misaligned destination", snip_rep_movs_ac, SA | DB | EDI1 | AC, 0, 0, 0, 4, 0, NONE, -1},
    {"push m32 AC misaligned stack", snip_push_ac, SA | AC, 0, 0, 0, 0, 0, NONE, -1},
    {"far call AC misaligned stack", snip_lcall_ac, SA | AC, 0, 0, 0, 0, 0, NONE, -1},
    {"lar AC misaligned operand", snip_lar_ac, SA | AC, 0, 0, 0, 0, 0, NONE, -1},
    {"paddq AC misaligned operand", snip_paddq_ac_mis, SA | AC, 0, 0, 0, 0, 0, MMX, -1},
    {"paddd AC aligned", snip_paddd_ac, SA | AC | STEP, 0, 0, 0, 0, 0, MMX, -1},
    {"mov load AC aligned", snip_ld32_ac, SA | AC, 0, 0, 0, 0, 0, NONE, -1},
    /* the XSAVE family with CR4.OSXSAVE clear (CiukiOS): #UD */
    {"xsave, OSXSAVE clear", snip_xsave, SA | NOXS, 0, 3, 0, 0, 0, XSAVE, 6},
    {"xrstor, OSXSAVE clear", snip_xrstor, SA | NOXS, 0, 3, 0, 0, 0, XSAVE, 6},
    {"xsaveopt, OSXSAVE clear", snip_xsaveopt, SA | NOXS, 0, 3, 0, 0, 0, XSAVEOPT, 6},
    {"xsavec, OSXSAVE clear", snip_xsavec, SA | NOXS, 0, 3, 0, 0, 0, XSAVEC, 6},
    /* CPL 0 only: the processor raises #GP(0) at CPL 3 before the access */
    {"xsaves at CPL 3", snip_xsaves, SA | NOXS, 0, 3, 0, 0, 0, XSAVES, 13},
    {"xrstors at CPL 3", snip_xrstors, SA | NOXS, 0, 3, 0, 0, 0, XSAVES, 13},
    /* no executor: the original fault is delivered */
    {"xsave with OSXSAVE set (not executed)", snip_xsave, SA, 0, 3, 0, 0, 0, XSAVE, 14},
};

#define AREA 4096u
static uint8_t *window, *ram_a, *ram_b, device[AREA];
struct op { uint32_t offset; unsigned bytes; bool store; };
static struct op ops[512];
static unsigned nops;
static int operand_fail;                   /* Part 13: the callback's error (a window gone) */
static int operand(void *ctx, uint32_t offset, unsigned bytes, bool store, uint32_t *value)
{
    (void)ctx;
    if (operand_fail) return operand_fail;
    if (offset >= AREA || bytes > AREA - offset) return -22;
    if (nops < sizeof(ops) / sizeof(*ops)) ops[nops++] = (struct op){offset, bytes, store};
    if (store) for (unsigned i = 0; i < bytes; i++) device[offset + i] = (uint8_t)(*value >> (8u * i));
    else { *value = 0; for (unsigned i = 0; i < bytes; i++) *value |= (uint32_t)device[offset + i] << (8u * i); }
    return 0;
}
static bool resolve(void *ctx, uint32_t address, struct user_trap_window *w)
{
    (void)ctx;
    uint32_t base = (uint32_t)(uintptr_t)window;
    if (address - base >= AREA) return false;
    *w = (struct user_trap_window){base, AREA, NULL, operand};
    return true;
}

static sigjmp_buf recover;
static volatile int raised;
static void fallback(int vector) { raised = vector; siglongjmp(recover, 1); }
/* SIGFPE, SIGILL, SIGBUS: an armed copy's exception belongs to the
 * original instruction (cancel first); entered with EFLAGS.AC cleared. */
void other_signal_c(int sig, siginfo_t *si, void *ctx);
void other_signal_c(int sig, siginfo_t *si, void *ctx)
{
    (void)sig; (void)si;
    user_trap_host_cancel(ctx);
    fallback((int)((ucontext_t *)ctx)->uc_mcontext.gregs[REG_TRAPNO]);
}
void other_signal(int sig, siginfo_t *si, void *ctx);
__asm__(".text\nother_signal:\npushfl\nandl $0xfffbffff, (%esp)\npopfl\njmp other_signal_c\n");

static int run(struct state *s, void (*snippet)(void))
{
    raised = -1;
    user_trap_target = snippet;
    if (!sigsetjmp(recover, 1)) user_trap_run(s);
    return raised;
}

static unsigned features;
/* LDT entry 0 (selector 7): a 32-bit writable data segment at base 0
 * limited to 64 KiB (not flat) */
static void ldt_install(void)
{
    struct user_desc d = {.entry_number = 0, .base_addr = 0, .limit = 0xffff, .seg_32bit = 1, .useable = 1};
    if (syscall(SYS_modify_ldt, 1, &d, sizeof(d)) == 0) features |= 1u << LDT;
}
static void detect(void)
{
    unsigned a, b, c, d;
    __get_cpuid(1, &a, &b, &c, &d);
    if (d & (1u << 23)) features |= 1u << MMX;
    if (d & (1u << 25)) features |= 1u << SSE;
    if (d & (1u << 26)) features |= 1u << SSE2;
    if (c & 1u) features |= 1u << SSE3;
    if (c & (1u << 23)) features |= 1u << POPCNT;
    if (c & (1u << 9)) features |= 1u << SSSE3;
    if (c & (1u << 19)) features |= 1u << SSE41;
    if (c & (1u << 20)) features |= 1u << SSE42;
    if (c & (1u << 22)) features |= 1u << MOVBE;
    if (c & (1u << 25)) features |= 1u << AES;
    if (c & (1u << 1)) features |= 1u << PCLMUL;
    if (c & (1u << 26)) features |= 1u << XSAVE;
    if (__get_cpuid_count(7, 0, &a, &b, &c, &d)) {
        if (b & (1u << 3)) features |= 1u << BMI1;
        if (b & (1u << 8)) features |= 1u << BMI2;
        if (b & (1u << 19)) features |= 1u << ADX;
        if (b & (1u << 23)) features |= 1u << CLFLUSHOPT;
        if (b & (1u << 24)) features |= 1u << CLWB;
        if (b & (1u << 29)) features |= 1u << SHA;
        if (c & (1u << 8)) features |= 1u << GFNI;
    }
    if ((features & (1u << XSAVE)) && __get_cpuid_count(13, 1, &a, &b, &c, &d)) {
        if (a & 1u) features |= 1u << XSAVEOPT;
        if (a & 2u) features |= 1u << XSAVEC;
        if (a & 8u) features |= 1u << XSAVES;
    }
    if (__get_cpuid(0x80000001u, &a, &b, &c, &d)) {
        if (c & (1u << 5)) features |= 1u << ABM;
        if (c & (1u << 6)) features |= 1u << SSE4A;
    }
}

static void fill(uint8_t *area)
{
    for (unsigned i = 0; i < AREA; i++) area[i] = (uint8_t)(i * 7u + 0x10u);
    uint8_t *p = area + 0x100;               /* the snippets address 0x100 + disp */
    const float f = 3.25f; const double dbl = -1234.5; const int32_t i32 = 4567; const int16_t i16 = -12;
    memcpy(p + 0x18, &dbl, 8);               /* m64 fp at 0x18 */
    memcpy(p + 0x14, &i32, 4);               /* m32 int at 0x14 */
    memcpy(p + 0x10, &f, 4);                 /* m32 fp at 0x10 (fild m64 reads 0x10..0x17) */
    memcpy(p + 0x12, &i16, 2);               /* m16 int at 0x12 (inside f: still a valid float) */
    memcpy(p + 0x10, &f, 2);
    static const uint8_t ext[10] = {0, 0, 0, 0, 0, 0, 0, 0xc0, 0xff, 0x3f};      /* 1.5 */
    memcpy(p + 0x50, ext, 10);
    static const uint8_t bcd[10] = {0x89, 0x67, 0x45, 0x23, 0x01, 0, 0, 0, 0, 0x80};
    memcpy(p + 0x60, bcd, 10);
    const uint16_t cw = 0x0b7f; memcpy(p + 0x70, &cw, 2);       /* round up, 53-bit precision, masked */
    const uint32_t mx = 0x3f80; memcpy(p + 0x74, &mx, 4);       /* round down, masked */
    memset(p + 0x40, 0, 4);                                      /* the zero divisor at 0x40 */
    const int32_t bounds[2] = {0x100, 0x200}; memcpy(p + 0x30, bounds, 8);
    /* Part 12: far pointers (m16:32 to the two targets, m16:16 to an
     * unmapped low offset) and selectors for VERR/VERW/LAR/LSL/ARPL */
    uint16_t cs, ds, gs;
    __asm__ volatile("movw %%cs, %0\n\tmovw %%ds, %1\n\tmovw %%gs, %2" : "=r"(cs), "=r"(ds), "=r"(gs));
    const uint32_t jt = (uint32_t)(uintptr_t)far_jmp_target, ct = (uint32_t)(uintptr_t)far_call_target;
    const uint16_t low = 0x1234, null = 0, rpl0 = 0xfff4;
    memcpy(p + 0xa0, &jt, 4); memcpy(p + 0xa4, &cs, 2);
    memcpy(p + 0xa8, &ct, 4); memcpy(p + 0xac, &cs, 2);
    memcpy(p + 0xb0, &low, 2); memcpy(p + 0xb2, &cs, 2);
    memcpy(p + 0xb4, &jt, 4); memcpy(p + 0xb8, &null, 2);      /* null selector: #GP(0) */
    memcpy(p + 0xc0, &ds, 2); memcpy(p + 0xc2, &cs, 2); memcpy(p + 0xc4, &gs, 2);
    memcpy(p + 0xc6, &null, 2); memcpy(p + 0xc8, &rpl0, 2);
    const uint16_t ds0 = ds & 0xfffcu; memcpy(p + 0xca, &ds0, 2);   /* Part 13: DS with RPL 0 */
}

static void initial(struct state *s, const struct tcase *c, uint32_t a, uint32_t b)
{
    memset(s, 0, sizeof(*s));
    s->eax = c->eax; s->ebx = c->ebx; s->ecx = c->ecx; s->edx = c->edx; s->ebp = 0x5150u;
    s->esi = (c->areas & SA) ? a + 0x100u : (c->areas & SB) ? b + 0x100u : 0;
    s->edi = (c->areas & DA) ? a + 0x100u : (c->areas & DB) ? b + 0x100u : 0;
    if (c->snippet == snip_fldenv || c->snippet == snip_fxrstor) s->esi = (c->areas & SA) ? a : b;
    if (c->snippet == snip_fldenv) s->esi = a + 0x300u;
    s->eflags = 0x202u | 0x1u | 0x40u;      /* IF, CF, ZF set */
    if (c->areas & AC) s->eflags |= 0x40000u;
    if (c->areas & EDI1) s->edi += 1u;
    if (c->areas & EDI7) s->edi += 0x700u;
    if (c->snippet == snip_paddd_gs) {
        uint32_t gsbase;
        __asm__ volatile("movl %%gs:0, %0" : "=r"(gsbase));
        s->ecx = a + 0x110u - gsbase;
    }
    /* x87: 1.0, pi, two values; MMX/XMM patterns; MXCSR default */
    uint8_t fx[512] __attribute__((aligned(16))) = {0};
    __asm__ volatile("fninit\n\tfld1\n\tfldpi\n\tfxsave %0" : "=m"(*(uint8_t(*)[512])fx));
    for (unsigned r = 0; r < 8; r++)
        for (unsigned i = 0; i < 16; i++) fx[160 + 16 * r + i] = (uint8_t)(0x31 * (r + 1) + i * 3);
    /* ST2-ST7 (empty, the MMX registers mm0-mm5 here): defined contents,
     * not what the previous run left in the physical registers */
    for (unsigned r = 2; r < 8; r++)
        for (unsigned i = 0; i < 10; i++) fx[32 + 16 * r + i] = (uint8_t)(0x17 * (r + 1) + i * 5);
    memcpy(s->fx, fx, 512);
    if (c->snippet == snip_maskmovq || c->snippet == snip_movd_mm || c->snippet == snip_pinsrw) {
        /* MMX registers live in the x87 stack bytes: give mm1/mm2 contents */
        __asm__ volatile("fxrstor %0\n\temms" : : "m"(*(uint8_t(*)[512])fx));
        static const uint64_t m1 = 0x0123456789abcdefull, m2 = 0x8000800080008000ull;
        __asm__ volatile("movq %1, %%mm1\n\tmovq %2, %%mm2\n\tfxsave %0" : "=m"(*(uint8_t(*)[512])s->fx)
                         : "m"(m1), "m"(m2) : "mm1", "mm2");
        __asm__ volatile("emms");
    }
    if (c->snippet == snip_maskmovdqu) for (unsigned i = 0; i < 16; i++) s->fx[160 + 32 + i] = (uint8_t)(i & 1 ? 0x80 : 0);
    if (c->areas & MXZ) { uint32_t mx = 0x1d80u; memcpy(s->fx + 24, &mx, 4); }   /* ZM clear */
}

static bool equal_state(const struct tcase *c, const struct state *n, const struct state *t, uint32_t a)
{
    bool ok = true;
    uint32_t base = (uint32_t)(uintptr_t)window;
#define REG(r) do { uint32_t x = n->r, y = t->r; \
        if ((c->areas & (SA | DA)) && x - a < AREA && y - base < AREA) { x -= a; y -= base; } \
        if (x != y) { fprintf(stderr, "  %s: " #r " native %08x trapped %08x\n", c->name, n->r, t->r); ok = false; } } while (0)
    REG(eax); REG(ebx); REG(ecx); REG(edx); REG(esi); REG(edi); REG(ebp);
#undef REG
    uint32_t keep = 0xfffff72au | c->flags;  /* defined flags plus the system bits */
    keep &= ~0x10000u;                         /* RF */
    if ((n->eflags & keep) != (t->eflags & keep)) {
        fprintf(stderr, "  %s: eflags native %08x trapped %08x\n", c->name, n->eflags, t->eflags);
        ok = false;
    }
    uint8_t fn[512], ft[512];
    memcpy(fn, n->fx, 512); memcpy(ft, t->fx, 512);
    uint32_t dn, dt;
    memcpy(&dn, fn + 16, 4); memcpy(&dt, ft + 16, 4);
    if (dn - a < AREA && dt - base < AREA) { dn -= a; dt -= base; memcpy(fn + 16, &dn, 4); memcpy(ft + 16, &dt, 4); }
    /* bytes 288-511 are reserved outside 64-bit mode (SDM Vol. 1 10.5.1) */
    if (memcmp(fn, ft, 288)) {
        for (unsigned i = 0; i < 288; i++) if (fn[i] != ft[i]) {
            fprintf(stderr, "  %s: fxsave byte %u native %02x trapped %02x\n", c->name, i, fn[i], ft[i]);
            break;
        }
        ok = false;
    }
    return ok;
}


/* ---- Part 12: data breakpoints and the program's single step ---------- */
static unsigned stepped_cases;
static struct { unsigned count; uint32_t eip, ecx, esi, edi, dr6, tf; int code; } event;
/* native: the perf breakpoint's or the single step's SIGTRAP (chained by
 * the harness), as a debugger's handler: record, clear TF, resume */
static void native_trap(int sig, siginfo_t *si, void *ctx)
{
    (void)sig;
    greg_t *g = ((ucontext_t *)ctx)->uc_mcontext.gregs;
    event.count++;
    event.eip = (uint32_t)g[REG_EIP]; event.ecx = (uint32_t)g[REG_ECX];
    event.esi = (uint32_t)g[REG_ESI]; event.edi = (uint32_t)g[REG_EDI];
    event.code = si->si_code;
    event.tf = (uint32_t)g[REG_EFL] & 0x100u;
    g[REG_EFL] &= ~0x100;
}
/* trapped: the #DB the executor raised */
static void trapped_debug(struct trap_frame *tf, uint32_t dr6)
{
    event.count++;
    event.eip = tf->eip; event.ecx = tf->ecx; event.esi = tf->esi; event.edi = tf->edi; event.dr6 = dr6;
    event.tf = tf->eflags & 0x100u;
    tf->eflags &= ~0x100u;
}
static int hw_breakpoint(uint32_t address, unsigned len, unsigned type)
{
    struct perf_event_attr a;
    memset(&a, 0, sizeof(a));
    a.type = PERF_TYPE_BREAKPOINT;
    a.size = sizeof(a);
    a.bp_type = type;
    a.bp_addr = address;
    a.bp_len = len;
    a.sample_period = 1;
    a.exclude_kernel = 1;
    a.exclude_hv = 1;
    a.sigtrap = 1;
    a.remove_on_exec = 1;
    a.sig_data = 1;
    return (int)syscall(SYS_perf_event_open, &a, 0, -1, -1, 0);
}
SNIP(tf_ld, "pushfl\norl $0x100, (%esp)\npopfl\nmovl 0x10(%esi), %eax\nnop")
SNIP(tf_paddd, "pushfl\norl $0x100, (%esp)\npopfl\npaddd 0x10(%esi), %mm0\nnop")
SNIP(tf_pextrd, "pushfl\norl $0x100, (%esp)\npopfl\npextrd $1, %xmm1, 0x22(%esi)\nnop")
SNIP(tf_lcall, "pushfl\norl $0x100, (%esp)\npopfl\nlcall *0xa8(%esi)\nnop")
SNIP(dr_paddd, "paddd 0x10(%esi), %mm0")
struct dcase { const char *name; void (*snippet)(void); unsigned areas; uint32_t ecx; unsigned feature;
               unsigned bp_area; uint32_t bp_offset; unsigned len; unsigned rw; };
static const struct dcase dtable[] = {
    /* data breakpoints: R/W 11 (read or write) or 01 (write), LEN 1/2/4 */
    {"bp: mov load hits", snip_ld32, SA, 0, NONE, SA, 0x110, 4, 3},
    {"bp: mov store misaligned hits", snip_st32_mis, SA, 0, NONE, SA, 0x120, 4, 1},
    {"bp: write-only, load misses", snip_ld32, SA, 0, NONE, SA, 0x110, 1, 1},
    {"bp: elsewhere, misses", snip_ld32, SA, 0, NONE, SA, 0x200, 4, 3},
    {"bp: rep movsd source element", snip_movs_from, SA | DB, 9, NONE, SA, 0x10c, 4, 3},
    {"bp: rep movsd destination in RAM", snip_movs_from, SA | DB, 9, NONE, SB, 0x108, 4, 1},
    {"bp: stepped load hits", snip_dr_paddd, SA, 0, MMX, SA, 0x114, 4, 3},
    {"bp: stepped store hits", snip_pextrd_st, SA, 0, SSE41, SA, 0x124, 2, 1},
    {"bp: far call pointer", snip_lcall, SA, 0, NONE, SA, 0x1a8, 4, 3},
    /* the program's single step (TF) */
    {"tf: mov load", snip_tf_ld, SA, 0, NONE, 0, 0, 0, 0},
    {"tf: stepped load", snip_tf_paddd, SA, 0, MMX, 0, 0, 0, 0},
    {"tf: stepped store", snip_tf_pextrd, SA, 0, SSE41, 0, 0, 0, 0},
    {"tf: stepped far call", snip_tf_lcall, SA, 0, NONE, 0, 0, 0, 0},
};
static void debug_tests(void)
{
    static uint8_t image[AREA], native_a[AREA], native_b[AREA];
    int probe = hw_breakpoint((uint32_t)(uintptr_t)ram_a, 4, HW_BREAKPOINT_W);
    if (probe < 0) { fprintf(stderr, "user-trap: perf hardware breakpoints unavailable: data breakpoint cases skipped\n"); }
    else close(probe);
    user_trap_host_debug = trapped_debug;
    for (unsigned k = 0; k < sizeof(dtable) / sizeof(*dtable); k++) {
        const struct dcase *d = &dtable[k];
        if (d->feature != NONE && !(features & (1u << d->feature))) continue;
        if (d->bp_area && probe < 0) continue;
        cases++;
        const struct tcase c = {d->name, d->snippet, d->areas, 0, 0, 0, d->ecx, 0, d->feature, -1};
        struct state n, t;
        fill(image);
        memcpy(ram_a, image, AREA); fill(ram_b);
        initial(&n, &c, (uint32_t)(uintptr_t)ram_a, (uint32_t)(uintptr_t)ram_b);
        memset(&event, 0, sizeof(event));
        int fd = -1;
        if (d->bp_area) {
            uint32_t at = (uint32_t)(uintptr_t)(d->bp_area == SA ? ram_a : ram_b) + d->bp_offset;
            fd = hw_breakpoint(at, d->len, d->rw == 1 ? HW_BREAKPOINT_W : HW_BREAKPOINT_RW);
            CHECK(fd >= 0);
        }
        int vn = run(&n, d->snippet);
        if (fd >= 0) close(fd);
        const __typeof__(event) ne = event;
        memcpy(native_a, ram_a, AREA); memcpy(native_b, ram_b, AREA);
        memcpy(device, image, AREA); fill(ram_b);
        initial(&t, &c, (uint32_t)(uintptr_t)window, (uint32_t)(uintptr_t)ram_b);
        memset(&event, 0, sizeof(event));
        if (d->bp_area) {
            static const uint32_t lens[5] = {0, 0, 1, 0, 3};
            user_trap_host_dr[0] = (uint32_t)(uintptr_t)(d->bp_area == SA ? window : ram_b) + d->bp_offset;
            user_trap_host_dr7 = 1u | d->rw << 16 | lens[d->len] << 18;
        }
        int vt = run(&t, d->snippet);
        user_trap_host_dr7 = 0;
        const __typeof__(event) te = event;
        uint32_t base = (uint32_t)(uintptr_t)window, a = (uint32_t)(uintptr_t)ram_a;
#define REB(x, y) ((x) - a < AREA && (y) - base < AREA ? (x) - a == (y) - base : (x) == (y))
        bool ok = vn == -1 && vt == -1 && ne.count == te.count;
        if (ok && ne.count) ok = ne.eip == te.eip && ne.tf == te.tf && REB(ne.ecx, te.ecx) && REB(ne.esi, te.esi) && REB(ne.edi, te.edi) &&
                                ((d->bp_area && (te.dr6 & 1u) && !(te.dr6 & 0x4000u)) ||
                                 (!d->bp_area && te.dr6 == 0x4000u));
#undef REB
        if (!ok) fprintf(stderr, "  %s: vector %d/%d events %u/%u eip %08x/%08x ecx %08x/%08x dr6 %08x code %d\n", d->name,
                         vn, vt, ne.count, te.count, ne.eip, te.eip, ne.ecx, te.ecx, te.dr6, ne.code);
        if (ok) ok = equal_state(&c, &n, &t, a);
        if (memcmp(native_a, device, AREA) || memcmp(native_b, ram_b, AREA)) { fprintf(stderr, "  %s: areas differ\n", d->name); ok = false; }
        if (!ok) failures++;
        fprintf(stderr, "  %-34s %s events=%u dr6=%08x\n", d->name, ok ? "ok" : "MISMATCH", te.count, te.dr6);
    }
    user_trap_host_debug = NULL;
}

/* ---- Part 12: the return path (proc/signal.c hide/show) ---------------- */
static unsigned return_calls;
static bool return_modify;
static void return_hook(struct trap_frame *tf)
{
    if (return_calls++ == 0 && return_modify) tf->ecx = 0x55aa55aau;    /* a handler changed the context */
}
static void hide_show_tests(void)
{
    if (!(features & (1u << SSE42))) return;
    static uint8_t image[AREA];
    for (int modify = 0; modify < 2; modify++) {
        cases++;
        const struct tcase c = {"hide/show", snip_crc32l, SA, 0, 0, 0, 0x12345678, 0, SSE42, -1};
        const struct tcase cn = {"hide/show", snip_crc32l, SA, 0, 0, 0, modify ? 0x55aa55aau : 0x12345678, 0, SSE42, -1};
        struct state n, t;
        fill(image);
        memcpy(ram_a, image, AREA); fill(ram_b);
        initial(&n, &cn, (uint32_t)(uintptr_t)ram_a, (uint32_t)(uintptr_t)ram_b);
        int vn = run(&n, snip_crc32l);
        memcpy(device, image, AREA);
        initial(&t, &c, (uint32_t)(uintptr_t)window, (uint32_t)(uintptr_t)ram_b);
        return_calls = 0;
        return_modify = modify;
        uint64_t stepped = user_trap_host_stats.stepped, completed = user_trap_host_stats.completed;
        user_trap_host_return = return_hook;
        int vt = run(&t, snip_crc32l);
        user_trap_host_return = NULL;
        bool ok = vn == -1 && vt == -1 && equal_state(&c, &n, &t, (uint32_t)(uintptr_t)ram_a) &&
                  return_calls == (modify ? 2u : 1u) && user_trap_host_stats.stepped - stepped == (modify ? 2u : 1u) &&
                  user_trap_host_stats.completed - completed == 1u && !user_trap_step_window();
        if (!ok) failures++;
        fprintf(stderr, "  %-34s %s returns=%u\n", modify ? "hide/show: frame changed, re-armed" : "hide/show: unchanged",
                ok ? "ok" : "MISMATCH", return_calls);
    }
}

/* ---- Part 12: the copy of forms this processor lacks -------------------- */
static uint8_t unit_code[16];
static const char unit_memory;
static bool unit_arm(const uint8_t *code, unsigned n, struct trap_frame *tf, struct user_trap_result *r)
{
    memset(unit_code, 0x90, sizeof(unit_code));
    memcpy(unit_code, code, n);
    uint16_t cs, ds, es, fs, gs, ss;
    __asm__ volatile("movw %%cs, %0\n\tmovw %%ds, %1\n\tmovw %%es, %2\n\tmovw %%fs, %3\n\tmovw %%gs, %4\n\tmovw %%ss, %5"
                     : "=r"(cs), "=r"(ds), "=r"(es), "=r"(fs), "=r"(gs), "=r"(ss));
    *tf = (struct trap_frame){.gs = gs, .fs = fs, .es = es, .ds = ds, .esi = (uint32_t)(uintptr_t)window + 0x100u,
                              .ecx = 0x01020304u, .vector = 14, .err = 4, .eip = (uint32_t)(uintptr_t)unit_code, .cs = cs,
                              .eflags = 0x202u, .user_esp = (uint32_t)(uintptr_t)&unit_memory, .user_ss = ss};
    struct user_trap_window w;
    uint8_t fsave[108], fx[512] __attribute__((aligned(16)));
    __asm__ volatile("fxsave %0\n\tfnsave %1\n\tfrstor %1" : "=m"(*(uint8_t(*)[512])fx), "=m"(*(uint8_t(*)[108])fsave));
    user_trap_host_fpu(fsave, fx, NULL);
    resolve(NULL, (uint32_t)(uintptr_t)window + 0x110u, &w);
    nops = 0;
    bool ok = user_trap_execute((const struct uaddr *)(const void *)&unit_memory, tf, (uint32_t)(uintptr_t)window + 0x110u,
                                &w, r);
    user_trap_host_fpu(NULL, NULL, NULL);
    return ok;
}
static void unit_checks(void)
{
    struct trap_frame tf;
    struct user_trap_result r;
    uint8_t copy[16], data[8];
    const uint32_t scratch = user_trap_host_scratch(), at = scratch + 4096u + 0x110u;
    const uint8_t at_le[4] = {(uint8_t)at, (uint8_t)(at >> 8), (uint8_t)(at >> 16), (uint8_t)(at >> 24)};
    fill(device);
    /* 3DNow! PFADD mm0, [esi+10h] (AMD 21928: 0F 0F /r, suffix 9E): the
     * copy is 0F 0F, ModRM 05 (disp32), the scratch address, the suffix;
     * the 8 operand bytes are in the scratch at the same page offset */
    cases++;
    static const uint8_t pfadd[5] = {0x0f, 0x0f, 0x46, 0x10, 0x9e};
    bool ok = scratch && unit_arm(pfadd, sizeof(pfadd), &tf, &r) && r.stepped == 1 && tf.eip == scratch &&
              (tf.eflags & 0x100u) && user_trap_step_window() == (uint32_t)(uintptr_t)window + 0x110u;
    if (ok) {
        memcpy(copy, (const void *)(uintptr_t)scratch, 8);
        memcpy(data, (const void *)(uintptr_t)at, 8);
        ok = copy[0] == 0x0f && copy[1] == 0x0f && copy[2] == 0x05 && !memcmp(copy + 3, at_le, 4) && copy[7] == 0x9e &&
             !memcmp(data, device + 0x110, 8) && nops == 2 && ops[0].offset == 0x110 && ops[1].offset == 0x114;
    }
    /* a #DB that is not the copy's single step (DR6.BS clear) does not
     * complete it: the original fault, unchanged */
    if (ok) {
        struct trap_frame done = tf;
        done.eip = scratch + 8u;
        uint32_t cr2 = 0;
        ok = !user_trap_step_finish((const struct uaddr *)(const void *)&unit_memory, &done, NULL, &r, &cr2) &&
             done.vector == 14 && done.err == 4 && done.eip == (uint32_t)(uintptr_t)unit_code && !(done.eflags & 0x100u) &&
             cr2 == (uint32_t)(uintptr_t)window + 0x110u && !user_trap_step_window();
    }
    if (!ok) failures++;
    fprintf(stderr, "  %-34s %s\n", "3DNow! pfadd copy (unit)", ok ? "ok" : "MISMATCH");
    /* MOVDIRI [esi+10h], ecx (0F 38 F9 /r): a store, nothing loaded; a
     * fault of the copy cancels it at the original instruction */
    cases++;
    static const uint8_t movdiri[5] = {0x0f, 0x38, 0xf9, 0x4e, 0x10};
    ok = unit_arm(movdiri, sizeof(movdiri), &tf, &r) && r.stepped == 1 && tf.eip == scratch && nops == 0;
    if (ok) {
        memcpy(copy, (const void *)(uintptr_t)scratch, 7);
        struct trap_frame fault = tf;
        fault.vector = 6;
        fault.eflags |= 0x10000u;
        ok = copy[0] == 0x0f && copy[1] == 0x38 && copy[2] == 0xf9 && copy[3] == 0x0d && !memcmp(copy + 4, at_le, 3) &&
             user_trap_step_cancel(&fault, NULL) && fault.eip == (uint32_t)(uintptr_t)unit_code &&
             (fault.eflags & ~0x10000u) == 0x202u && !user_trap_step_window();
    }
    if (!ok) failures++;
    fprintf(stderr, "  %-34s %s\n", "movdiri copy, cancel (unit)", ok ? "ok" : "MISMATCH");
    /* refused: LOCK (#UD while decoding), a register operand, an operand
     * outside the window */
    cases++;
    static const uint8_t lock_paddb[5] = {0xf0, 0x0f, 0xfc, 0x46, 0x10};
    ok = !unit_arm(lock_paddb, sizeof(lock_paddb), &tf, &r) && !r.stepped && !user_trap_step_window();
    if (!ok) failures++;
    fprintf(stderr, "  %-34s %s\n", "lock prefix refused (unit)", ok ? "ok" : "MISMATCH");
}

/* ---- Part 13: review r1 findings 6, 7, 8 -------------------------------- */
static uint8_t *ram_ro;                    /* two pages: read/write, then read-only */
static bool same_fault(const char *name, const struct user_trap_host_stats *n, const struct user_trap_host_stats *t,
                       uint32_t a)
{
    uint32_t base = (uint32_t)(uintptr_t)window;
    bool ok = n->fault_address == t->fault_address && n->fault_err == t->fault_err && n->fault_eip == t->fault_eip &&
              n->fault_ecx == t->fault_ecx && n->fault_edi == t->fault_edi &&
              (n->fault_esi == t->fault_esi || n->fault_esi - a == t->fault_esi - base);
    if (!ok)
        fprintf(stderr, "  %s: fault native cr2 %08x err %x eip %08x ecx %08x esi %08x edi %08x, trapped %08x %x %08x "
                "%08x %08x %08x\n", name, n->fault_address, n->fault_err, n->fault_eip, n->fault_ecx, n->fault_esi,
                n->fault_edi, t->fault_address, t->fault_err, t->fault_eip, t->fault_ecx, t->fault_esi, t->fault_edi);
    return ok;
}
/* One instruction at `code` with ESI at `esi`, executed directly on the
 * window w (no signal): the kernel hook's call. */
static bool direct(const uint8_t *code, unsigned n, uint32_t esi, uint32_t address, const struct user_trap_window *w,
                   struct trap_frame *tf, struct user_trap_result *r)
{
    memset(unit_code, 0x90, sizeof(unit_code));
    memcpy(unit_code, code, n);
    uint16_t cs, ds, es, fs, gs, ss;
    __asm__ volatile("movw %%cs, %0\n\tmovw %%ds, %1\n\tmovw %%es, %2\n\tmovw %%fs, %3\n\tmovw %%gs, %4\n\tmovw %%ss, %5"
                     : "=r"(cs), "=r"(ds), "=r"(es), "=r"(fs), "=r"(gs), "=r"(ss));
    *tf = (struct trap_frame){.gs = gs, .fs = fs, .es = es, .ds = ds, .esi = esi, .eax = 0xaabbccddu,
                              .ecx = 0x01020304u, .vector = 14, .err = 6, .eip = (uint32_t)(uintptr_t)unit_code, .cs = cs,
                              .eflags = 0x202u, .user_esp = (uint32_t)(uintptr_t)&unit_memory, .user_ss = ss};
    nops = 0;
    return user_trap_execute((const struct uaddr *)(const void *)&unit_memory, tf, address, w, r);
}
static void part13_tests(void)
{
    struct state n, t;
    /* finding 8c: rep movsd from the window into memory that turns
     * read-only at the fifth element: the page fault names that element
     * (its page not yet paged in, then resident: P clear, then set) */
    for (unsigned resident = 0; resident < 2u; resident++) {
        cases++;
        const struct tcase c = {resident ? "rep movsd into a resident read-only page" : "rep movsd into a read-only page",
                                snip_movs_from, SA, 0, 0, 0, 9, 0, NONE, -1};
        uint8_t native_ro[16];
        if (resident) { volatile uint8_t touch = ram_ro[AREA]; (void)touch; }
        fill(ram_a); memset(ram_ro, 0x11, 4096);
        initial(&n, &c, (uint32_t)(uintptr_t)ram_a, 0);
        n.edi = (uint32_t)(uintptr_t)ram_ro + 4096u - 16u;
        int vn = run(&n, snip_movs_from);
        const struct user_trap_host_stats ns = user_trap_host_stats;
        memcpy(native_ro, ram_ro + 4096 - 16, 16);
        fill(device); memset(ram_ro, 0x11, 4096);
        initial(&t, &c, (uint32_t)(uintptr_t)window, 0);
        t.edi = n.edi;
        int vt = run(&t, snip_movs_from);
        bool ok = vn == 14 && vt == 14 && same_fault(c.name, &ns, &user_trap_host_stats, (uint32_t)(uintptr_t)ram_a) &&
                  ns.fault_address == (uint32_t)(uintptr_t)ram_ro + 4096u && ns.fault_ecx == 5u &&
                  ns.fault_err == (resident ? 7u : 6u) && !memcmp(native_ro, ram_ro + 4096 - 16, 16);
        if (!ok) failures++;
        fprintf(stderr, "  %-34s %s vector=%d cr2=+%x err=%x ecx=%u\n", c.name, ok ? "ok" : "MISMATCH", vt,
                user_trap_host_stats.fault_address - (uint32_t)(uintptr_t)ram_ro, user_trap_host_stats.fault_err,
                user_trap_host_stats.fault_ecx);
    }
    /* finding 6 (the reviewer's probe): a window store, then a store
     * straddling into a read-only page in the same burst: nothing of the
     * second store is written before its page fault */
    {
        cases++;
        const struct tcase c = {"burst store into a read-only page", snip_store_split, SA, 0, 0x11223344, 0x55667788, 0,
                                0, NONE, -1};
        uint8_t native_ro[4];
        fill(ram_a); memset(ram_ro, 0x11, 4096);
        initial(&n, &c, (uint32_t)(uintptr_t)ram_a, 0);
        n.edi = (uint32_t)(uintptr_t)ram_ro + 4096u - 2u;
        int vn = run(&n, snip_store_split);
        const struct user_trap_host_stats ns = user_trap_host_stats;
        memcpy(native_ro, ram_ro + 4096 - 4, 4);
        uint8_t native_a4[4];
        memcpy(native_a4, ram_a + 0x110, 4);
        fill(device); memset(ram_ro, 0x11, 4096);
        initial(&t, &c, (uint32_t)(uintptr_t)window, 0);
        t.edi = n.edi;
        uint64_t resumed = user_trap_host_stats.resumed;
        int vt = run(&t, snip_store_split);
        bool ok = vn == 14 && vt == 14 && user_trap_host_stats.resumed > resumed &&
                  same_fault(c.name, &ns, &user_trap_host_stats, (uint32_t)(uintptr_t)ram_a) &&
                  !memcmp(native_ro, ram_ro + 4096 - 4, 4) && native_ro[2] == 0x11 && native_ro[3] == 0x11 &&
                  !memcmp(native_a4, device + 0x110, 4);
        if (!ok) failures++;
        fprintf(stderr, "  %-34s %s vector=%d bytes %02x %02x | %02x %02x\n", c.name, ok ? "ok" : "MISMATCH", vt,
                ram_ro[4092], ram_ro[4093], ram_ro[4094], ram_ro[4095]);
    }
    /* finding 6, the fault's own instruction: a store straddling the
     * window's start writes its ordinary part only after the window part;
     * a read-only ordinary part faults first, naming its own address */
    {
        cases++;
        uint8_t *edge = mmap(NULL, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        bool ok = edge != MAP_FAILED && !mprotect(edge + 4096, 4096, PROT_NONE);
        if (ok) {
            const uint32_t at = (uint32_t)(uintptr_t)edge + 4096u;
            const struct user_trap_window w = {at, 4096u, NULL, operand};
            static const uint8_t store[3] = {0x89, 0x46, 0xfe};          /* mov [esi-2], eax */
            struct trap_frame tf;
            struct user_trap_result r;
            memset(edge, 0x11, 4096);
            fill(device);
            operand_fail = -19;                                            /* -ENODEV: the window is gone */
            ok = !direct(store, 3, at, at, &w, &tf, &r) && tf.vector == 14 && r.error == -19 && r.cr2 == at &&
                 edge[4094] == 0x11 && edge[4095] == 0x11;
            operand_fail = 0;
            ok = ok && direct(store, 3, at, at, &w, &tf, &r) && edge[4094] == 0xdd && edge[4095] == 0xcc &&
                 device[0] == 0xbb && device[1] == 0xaa && nops == 1 && ops[0].bytes == 2 && ops[0].store;
            memset(edge, 0x11, 4096);
            fill(device);
            ok = ok && !mprotect(edge, 4096, PROT_READ);
            ok = ok && !direct(store, 3, at, at, &w, &tf, &r) && tf.vector == 14 && nops == 0 && !r.error &&
                 r.cr2 == at - 2u && tf.err == 7u && device[0] == (uint8_t)0x10;
        }
        if (edge != MAP_FAILED) munmap(edge, 8192);
        if (!ok) failures++;
        fprintf(stderr, "  %-34s %s\n", "straddling store order (unit)", ok ? "ok" : "MISMATCH");
    }
    /* finding 8a/8b: segment loads from the window */
    {
        cases++;
        uint16_t ds;
        __asm__ volatile("movw %%ds, %0" : "=r"(ds));
        const uint16_t absent = 0x0053u;                                    /* GDT entry 10, RPL 3 */
        user_trap_host_absent = absent;
        struct trap_frame tf;
        struct user_trap_result r;
        static const uint8_t mov_es[3] = {0x8e, 0x46, 0x10}, lss[4] = {0x0f, 0xb2, 0x4e, 0x10};
        fill(device);
        device[0x110] = (uint8_t)(ds & 0xfffcu); device[0x111] = (uint8_t)(ds >> 8);
        bool ok = unit_arm(mov_es, 3, &tf, &r) && tf.es == (ds & 0xfffcu);                 /* RPL 0: loaded */
        device[0x110] = (uint8_t)absent; device[0x111] = 0;
        ok = ok && !unit_arm(mov_es, 3, &tf, &r) && tf.vector == 11 && tf.err == (absent & 0xfffcu);   /* #NP */
        device[0x114] = (uint8_t)absent; device[0x115] = 0;
        ok = ok && !unit_arm(lss, 4, &tf, &r) && tf.vector == 12 && tf.err == (absent & 0xfffcu);      /* #SS */
        device[0x114] = (uint8_t)(ds & 0xfffcu); device[0x115] = (uint8_t)(ds >> 8);
        ok = ok && !unit_arm(lss, 4, &tf, &r) && tf.vector == 13 && tf.err == (ds & 0xfffcu);          /* SS RPL 0 */
        user_trap_host_absent = 0;
        if (!ok) failures++;
        fprintf(stderr, "  %-34s %s\n", "segment load RPL, #NP, #SS (unit)", ok ? "ok" : "MISMATCH");
    }
    /* finding 7: a system call from the armed copy drops the step and
     * restores the program's TF */
    {
        cases++;
        static const uint8_t pfadd[5] = {0x0f, 0x0f, 0x46, 0x10, 0x9e};
        struct trap_frame tf;
        struct user_trap_result r;
        fill(device);
        bool ok = user_trap_host_scratch() && unit_arm(pfadd, sizeof(pfadd), &tf, &r) && r.stepped == 1 &&
                  (tf.eflags & 0x100u) && user_trap_step_window();
        tf.eip += 2u;                                                       /* int 0x80 in the rewritten copy */
        user_trap_step_drop(&tf);
        ok = ok && !user_trap_step_window() && !(tf.eflags & 0x100u);
        if (!ok) failures++;
        fprintf(stderr, "  %-34s %s\n", "step dropped at a syscall (unit)", ok ? "ok" : "MISMATCH");
    }
}

/* ---- Part 14 (review r2 finding 2): ordinary pages not resident under the
 * board's lock. proc/uaddr.c does not page in under a preemption hold; the
 * executor reports the exact page (user_trap_result.resolve), arch/trap.c
 * resolves it after the lock and the instruction runs again. Each case runs
 * one instruction natively and trapped, with the ordinary buffer's pages
 * marked not resident (or copy-on-write) for the trapped run only, and
 * compares the results and the resolutions the trapped run needed. */
static uint8_t *fresh;                      /* three ordinary pages */
static unsigned wide_max;                   /* the largest operand count of one call */
static bool resolved_case(const char *name, void (*snippet)(void), unsigned areas, uint32_t ecx, uint32_t other,
                          uint32_t evict, uint32_t evict_bytes, bool cow, unsigned want, uint32_t first, uint32_t last,
                          uint32_t err)
{
    static uint8_t native_fresh[3 * AREA], native_a[AREA];
    cases++;
    const struct tcase c = {name, snippet, areas, 0, 0x11223344u, 0, ecx, 0, NONE, -1};
    struct state n, t;
    fill(ram_a);
    for (unsigned i = 0; i < 3u * AREA; i++) fresh[i] = (uint8_t)(i * 5u + 1u);
    initial(&n, &c, (uint32_t)(uintptr_t)ram_a, other);
    int vn = run(&n, snippet);
    memcpy(native_fresh, fresh, sizeof(native_fresh)); memcpy(native_a, ram_a, AREA);
    fill(device);
    for (unsigned i = 0; i < 3u * AREA; i++) fresh[i] = (uint8_t)(i * 5u + 1u);
    initial(&t, &c, (uint32_t)(uintptr_t)window, other);
    user_trap_host_evict(evict, evict_bytes, cow);
    uint64_t before = user_trap_host_stats.resolutions;
    user_trap_host_stats.first_resolved = user_trap_host_stats.resolved_address = 0;   /* this case only */
    user_trap_host_stats.resolved_eip = user_trap_host_stats.repeats = 0;
    int vt = run(&t, snippet);
    user_trap_host_evict_clear();
    unsigned got = (unsigned)(user_trap_host_stats.resolutions - before);
    bool ok = vn == -1 && vt == -1 && equal_state(&c, &n, &t, (uint32_t)(uintptr_t)ram_a) &&
              !memcmp(native_a, device, AREA) && !memcmp(native_fresh, fresh, sizeof(native_fresh)) && got == want &&
              user_trap_host_stats.first_resolved == first && user_trap_host_stats.resolved_address == last &&
              user_trap_host_stats.resolved_err == err;
    if (!ok) failures++;
    fprintf(stderr, "  %-34s %s vector=%d native=%d resolutions=%u first=+%x last=+%x err=%x\n", name,
            ok ? "ok" : "MISMATCH", vt, vn, got, user_trap_host_stats.first_resolved - (uint32_t)(uintptr_t)fresh,
            user_trap_host_stats.resolved_address - (uint32_t)(uintptr_t)fresh, user_trap_host_stats.resolved_err);
    return ok;
}
static void part14_tests(void)
{
    const uint32_t f = (uint32_t)(uintptr_t)fresh;
    /* rep movsd from the window into a buffer never touched (a fresh
     * malloc): one resolution of the destination page, then the copy */
    resolved_case("rep movsd into a page not present", snip_movs_from, SA | DB, 9, f, f, AREA, false, 1, f + 0x100u,
                  f + 0x100u, 6u);
    /* the same into a copy-on-write page (resident: P set) */
    resolved_case("rep movsd into a copy-on-write page", snip_movs_from, SA | DB, 9, f, f, AREA, true, 1, f + 0x100u,
                  f + 0x100u, 7u);
    /* rep movsd from a page not present into the window (a load: the
     * shared zero frame, which a load may read) */
    resolved_case("rep movsd from a page not present", snip_movs_to, SB | DA, 9, f, f, AREA, false, 1, f + 0x100u,
                  f + 0x100u, 4u);
    /* a store straddling two pages: the page that failed is named, the
     * first when both are not present (CR2 of the processor's own access),
     * never the next one by its rights (the Part 13 guess looped here) */
    resolved_case("straddling store, first page", snip_movs_from, SA | DB, 1, f + AREA - 2u - 0x100u, f, AREA, false, 1,
                  f + AREA - 2u, f + AREA - 2u, 6u);
    resolved_case("straddling store, both pages", snip_movs_from, SA | DB, 1, f + AREA - 2u - 0x100u, f, 2u * AREA,
                  false, 2, f + AREA - 2u, f + AREA, 6u);
    resolved_case("straddling store, second page", snip_movs_from, SA | DB, 1, f + AREA - 2u - 0x100u, f + AREA, AREA,
                  false, 1, f + AREA, f + AREA, 6u);
    /* the single-step scratch paged out (a fresh mapping, or reclaimed):
     * its code page, then its data page, resolved before the copy runs */
    if (features & (1u << MMX)) {
        cases++;
        if (!user_trap_host_scratch()) (void)arch_user_step(true);
        const uint32_t scratch = user_trap_host_scratch();
        const struct tcase c = {"paddb mm, m64, scratch paged out", snip_paddb_mem, SA | STEP, 0, 0, 0, 0, 0, MMX, -1};
        struct state n, t;
        fill(ram_a);
        initial(&n, &c, (uint32_t)(uintptr_t)ram_a, 0);
        int vn = run(&n, snip_paddb_mem);
        fill(device);
        initial(&t, &c, (uint32_t)(uintptr_t)window, 0);
        user_trap_host_evict(scratch, USER_TRAP_SCRATCH, false);
        uint64_t before = user_trap_host_stats.resolutions, stepped = user_trap_host_stats.stepped;
        user_trap_host_stats.first_resolved = user_trap_host_stats.resolved_address = 0;
        user_trap_host_stats.resolved_eip = user_trap_host_stats.repeats = 0;
        int vt = run(&t, snip_paddb_mem);
        user_trap_host_evict_clear();
        unsigned got = (unsigned)(user_trap_host_stats.resolutions - before);
        bool ok = scratch && vn == -1 && vt == -1 && equal_state(&c, &n, &t, (uint32_t)(uintptr_t)ram_a) && got == 2u &&
                  user_trap_host_stats.first_resolved == scratch &&
                  user_trap_host_stats.resolved_address == scratch + 4096u + 0x110u &&
                  user_trap_host_stats.stepped == stepped + 1u && !user_trap_step_window();
        if (!ok) failures++;
        fprintf(stderr, "  %-34s %s vector=%d native=%d resolutions=%u\n", c.name, ok ? "ok" : "MISMATCH", vt, vn, got);
    }
}

/* ---- Part 15 (review r3): the single-step completion and stores whose
 * ordinary part is not resident, under the board's lock.
 * Finding 1: a page the completion needs and finds not resident is
 * resolved and the instruction runs again (the copy undone), never a page
 * fault the program sees: the scratch data page or the stack a far CALL
 * pushed, reclaimed between the step and its finish (arch/trap.c's #DB
 * waiting for the board's lock while the pager runs:
 * user_trap_host_step_hook), and the ordinary head of a store straddling
 * the window's first byte, which the native step never touched.
 * Finding 2: a store makes its window part once: the ordinary part is
 * checked resident and writable before the window part (store_ready). Each
 * differential row runs natively and trapped and compares the registers,
 * the bytes, the window stores and the resolutions. */
static unsigned reclaim_what;               /* 1: the scratch data page, 2: the stack page */
static uint32_t reclaimed;
static void reclaim_hook(const struct trap_frame *tf)
{
    const struct user_trap_step *s = arch_user_step(false);
    user_trap_host_step_hook = NULL;          /* one reclaim, before this finish */
    reclaimed = reclaim_what == 1u ? s->data : tf->user_esp;
    user_trap_host_page_out(reclaimed, reclaim_what == 1u ? s->bytes : 8u);
}
static unsigned window_stores(void)
{
    unsigned n = 0;
    for (unsigned i = 0; i < nops; i++) n += ops[i].store;
    return n;
}
static void resolutions_reset(void)
{
    user_trap_host_stats.first_resolved = user_trap_host_stats.resolved_address = 0;
    user_trap_host_stats.resolved_eip = user_trap_host_stats.repeats = user_trap_host_stats.resolved_err = 0;
}
static void reclaim_case(const char *name, void (*snippet)(void), uint32_t flags, uint32_t ecx, unsigned feature,
                         unsigned what, unsigned stores, uint32_t err)
{
    if (feature != NONE && !(features & (1u << feature))) return;
    static uint8_t native_a[AREA];
    cases++;
    const struct tcase c = {name, snippet, SA | STEP, flags, 0, 0, ecx, 0, feature, -1};
    struct state n, t;
    fill(ram_a);
    initial(&n, &c, (uint32_t)(uintptr_t)ram_a, 0);
    int vn = run(&n, snippet);
    memcpy(native_a, ram_a, AREA);
    fill(device);
    initial(&t, &c, (uint32_t)(uintptr_t)window, 0);
    reclaim_what = what;
    reclaimed = 0;
    resolutions_reset();
    const struct user_trap_host_stats before = user_trap_host_stats;
    nops = 0;
    user_trap_host_step_hook = reclaim_hook;
    int vt = run(&t, snippet);
    user_trap_host_step_hook = NULL;
    user_trap_host_evict_clear();
    const struct user_trap_host_stats *a = &user_trap_host_stats;
    unsigned got = (unsigned)(a->resolutions - before.resolutions);
    unsigned from_step = (unsigned)(a->step_resolutions - before.step_resolutions);
    bool ok = vn == -1 && vt == -1 && equal_state(&c, &n, &t, (uint32_t)(uintptr_t)ram_a) &&
              !memcmp(native_a, device, AREA) && reclaimed && got == 1u && from_step == 1u &&
              a->first_resolved == reclaimed && a->resolved_err == err && window_stores() == stores &&
              a->stepped - before.stepped == 2u && a->completed - before.completed == 1u && !user_trap_step_window();
    if (!ok) failures++;
    fprintf(stderr, "  %-34s %s vector=%d native=%d resolutions=%u (step %u) err=%x window stores=%u armed=%u\n", name,
            ok ? "ok" : "MISMATCH", vt, vn, got, from_step, a->resolved_err, window_stores(),
            (unsigned)(a->stepped - before.stepped));
}
/* An ordinary page, the window (one page), an ordinary page: an operand
 * straddling the window's first or last byte. The native run has three
 * read/write pages; the trapped run makes the middle one the window
 * (PROT_NONE, the global `window` while it runs) and marks the head or
 * tail page not resident (1) or copy-on-write (2). */
static uint8_t *edge;
struct ecase {
    const char *name; void (*snippet)(void); unsigned feature;
    int32_t esi, edi;                         /* relative to the window */
    uint32_t flags, eax, ecx;
    uint32_t mark; unsigned kind;             /* the page marked, relative to the window (-4096: head, 4096: tail) */
    unsigned want, from_step;                 /* resolutions, of which by the step's completion */
    int32_t first; uint32_t err;              /* the first page resolved (relative), the last error code */
    unsigned stores;                          /* window stores */
};
static void edge_case(const struct ecase *e)
{
    if (e->feature != NONE && !(features & (1u << e->feature))) return;
    static uint8_t native[3 * AREA];
    cases++;
    uint8_t *win = edge + AREA;
    const uint32_t w = (uint32_t)(uintptr_t)win;
    const struct tcase c = {e->name, e->snippet, 0, e->flags, e->eax, 0, e->ecx, 0, e->feature, -1};
    struct state n, t;
    bool ok = !mprotect(win, AREA, PROT_READ | PROT_WRITE);
    for (unsigned i = 0; i < 3u * AREA; i++) edge[i] = (uint8_t)(i * 5u + 1u);
    fill(win);
    edge[AREA - 1u] = 0xf4;                   /* a selector's low byte, RPL 0 (ARPL) */
    initial(&n, &c, w, 0);
    n.esi = w + (uint32_t)e->esi; n.edi = w + (uint32_t)e->edi;
    int vn = run(&n, e->snippet);
    memcpy(native, edge, sizeof(native));
    for (unsigned i = 0; i < 3u * AREA; i++) edge[i] = (uint8_t)(i * 5u + 1u);
    fill(device);
    edge[AREA - 1u] = 0xf4;
    ok = ok && !mprotect(win, AREA, PROT_NONE);
    uint8_t *const saved = window;
    window = win;
    initial(&t, &c, w, 0);
    t.esi = n.esi; t.edi = n.edi;             /* the same addresses */
    user_trap_host_evict(w + (uint32_t)e->mark, AREA, e->kind == 2u);
    resolutions_reset();
    const struct user_trap_host_stats before = user_trap_host_stats;
    nops = 0;
    int vt = run(&t, e->snippet);
    user_trap_host_evict_clear();
    ok = ok && equal_state(&c, &n, &t, w);
    window = saved;
    const struct user_trap_host_stats *a = &user_trap_host_stats;
    unsigned got = (unsigned)(a->resolutions - before.resolutions);
    unsigned from_step = (unsigned)(a->step_resolutions - before.step_resolutions);
    ok = ok && vn == -1 && vt == -1 && !memcmp(native, edge, AREA) && !memcmp(native + AREA, device, AREA) &&
         !memcmp(native + 2u * AREA, edge + 2u * AREA, AREA) && got == e->want && from_step == e->from_step &&
         a->first_resolved == w + (uint32_t)e->first && a->resolved_err == e->err && window_stores() == e->stores &&
         !user_trap_step_window();
    if (!ok) failures++;
    fprintf(stderr, "  %-34s %s vector=%d native=%d resolutions=%u (step %u) first=%+d err=%x window stores=%u\n",
            e->name, ok ? "ok" : "MISMATCH", vt, vn, got, from_step, (int)(a->first_resolved - w), a->resolved_err,
            window_stores());
}
static void part15_tests(void)
{
    /* finding 1, trigger A: a reclaim between the step and its finish
     * (the reviewer's probe A1); ARPL with ZF set and PEXTRD store through
     * the scratch data page, a far CALL's return fix-up on the stack */
    reclaim_case("pextrd m32, scratch reclaimed at #DB", snip_pextrd_st, 0, 0, SSE41, 1, 1, 4u);
    reclaim_case("arpl adjusts, scratch reclaimed at #DB", snip_arpl_adjust, 0x40u, 3, NONE, 1, 1, 4u);
    reclaim_case("far call m16:32, stack reclaimed at #DB", snip_lcall, 0, 0, NONE, 2, 0, 6u);
    /* trigger B: a stepped store straddling the window's first byte, its
     * head page never touched by the native step (probe A3). ARPL reads
     * its operand at the arm: a page not present is first mapped to the
     * shared zero frame for that load, then broken by the store (two
     * resolutions, as the kernel's own faults on a read and then a write);
     * a copy-on-write head needs the store's resolution only. */
    static const struct ecase rows[] = {
        {"pextrd [win-2], head not present", snip_pextrd_st, SSE41, -0x24, 0, 0, 0, 0, -4096, 1, 1, 1, -2, 6u, 1},
        {"arpl [win-1], head copy-on-write", snip_arpl_adjust, NONE, -0xc9, 0, 0x40u, 0, 3, -4096, 2, 1, 1, -1, 7u, 1},
        {"arpl [win-1], head not present", snip_arpl_adjust, NONE, -0xc9, 0, 0x40u, 0, 3, -4096, 1, 2, 1, -1, 7u, 1},
        /* finding 2: the emulator's store (probe B1: two window stores) */
        {"mov [win-2], eax, head not present", snip_st32_head, NONE, 0, 0, 0, 0xa1b2c3d4u, 0, -4096, 1, 1, 0, -2, 6u, 1},
        /* the same class: MASKMOVDQU across the window's last byte (AT&T
         * order: XMM1 is the mask, its bytes 10-15 selected), two selected
         * bytes in the window, then four in a tail page not present: every
         * run is checked before the first window store */
        {"maskmovdqu [end-12], tail not present", snip_maskmovdqu, SSE2, 0, 4096 - 12, 0, 0, 0, 4096, 1, 1, 0, 4096, 6u, 1},
    };
    for (unsigned i = 0; i < sizeof(rows) / sizeof(*rows); i++) edge_case(&rows[i]);
    /* finding 2, FXSAVE without CR4.OSFXSR: two stores of one instruction
     * (bytes 0-23, then 32-159), the first wholly in the window, the
     * second ending in a tail page not present: nothing reaches the window
     * before the tail's resolution, then each store once (unit) */
    {
        cases++;
        uint8_t *win = edge + AREA;
        const uint32_t w = (uint32_t)(uintptr_t)win, at = w + AREA - 64u;
        const struct user_trap_window tw = {w, AREA, NULL, operand};
        static const uint8_t fxsave_esi[3] = {0x0f, 0xae, 0x06};          /* fxsave [esi] */
        uint8_t fsave[108], fx[512] __attribute__((aligned(16)));
        __asm__ volatile("fxsave %0\n\tfnsave %1\n\tfrstor %1" : "=m"(*(uint8_t(*)[512])fx), "=m"(*(uint8_t(*)[108])fsave));
        struct trap_frame tf;
        struct user_trap_result r;
        bool ok = !mprotect(win, AREA, PROT_NONE);
        memset(edge + 2u * AREA, 0x5a, AREA);
        fill(device);
        user_trap_host_osfxsr = 0;
        user_trap_host_fpu(fsave, fx, NULL);
        user_trap_host_evict(w + AREA, AREA, false);
        ok = ok && !direct(fxsave_esi, 3, at, at, &tw, &tf, &r) && tf.vector == 14 && nops == 0 && !r.error &&
             r.resolve.address == w + AREA && r.resolve.err == 6u && edge[2u * AREA] == 0x5a;
        user_trap_host_evict_clear();
        ok = ok && direct(fxsave_esi, 3, at, at, &tw, &tf, &r) && nops == 14u && window_stores() == 14u &&
             !memcmp(device + AREA - 64u, fx, 24) && !memcmp(device + AREA - 32u, fx + 32, 32) &&
             !memcmp(edge + 2u * AREA, fx + 64, 96) && edge[2u * AREA + 96u] == 0x5a;
        user_trap_host_fpu(NULL, NULL, NULL);
        user_trap_host_osfxsr = 1;
        if (!ok) failures++;
        fprintf(stderr, "  %-34s %s\n", "fxsave (no OSFXSR), tail not present (unit)", ok ? "ok" : "MISMATCH");
    }
}

/* Review r4 finding 1 (lead, 2026-12-22): a multi-store form after a window
 * store in the same burst (the reviewer's probes M1 and F1). It ends the
 * burst and runs as its own fault, so no budget check can stop it between
 * two stores and no window store is repeated: the call retires the first
 * instruction only (EIP at the second, one window store). Revert control:
 * without the refusal the burst executes the form (EIP past it, more than
 * one window store). */
static void part16_tests(void)
{
    uint8_t *win = edge + AREA;
    const uint32_t w = (uint32_t)(uintptr_t)win;
    const struct user_trap_window tw = {w, AREA, NULL, operand};
    uint8_t fsave[108], fx[512] __attribute__((aligned(16)));
    __asm__ volatile("fxsave %0\n\tfnsave %1\n\tfrstor %1" : "=m"(*(uint8_t(*)[512])fx), "=m"(*(uint8_t(*)[108])fsave));
    for (unsigned i = 0; i < 16; i++) fx[176 + i] = (uint8_t)(i & 1 ? 0x80 : 0);   /* XMM1: the mask */
    static const uint8_t mask_code[] = {0x89, 0x46, 0x10, 0x66, 0x0f, 0xf7, 0xd1};  /* mov [esi+16], eax; maskmovdqu xmm2, xmm1 */
    static const uint8_t fx_code[] = {0x89, 0x46, 0x10, 0x0f, 0xae, 0x06};          /* mov [esi+16], eax; fxsave [esi] */
    for (unsigned form = 0; form < 2u; form++) {
        if (!form && !(features & (1u << SSE2))) continue;   /* the host has SSE2 on every supported build machine */
        cases++;
        struct trap_frame tf;
        struct user_trap_result r;
        bool ok = !mprotect(win, AREA, PROT_NONE);
        fill(device);
        user_trap_host_osfxsr = form ? 0 : 1;
        user_trap_host_fpu(fsave, fx, NULL);
        const uint8_t *code = form ? fx_code : mask_code;
        unsigned n = form ? sizeof(fx_code) : sizeof(mask_code);
        memset(unit_code, 0x90, sizeof(unit_code));
        memcpy(unit_code, code, n);
        uint16_t cs, ds, es, fs, gs, ss;
        __asm__ volatile("movw %%cs, %0\n\tmovw %%ds, %1\n\tmovw %%es, %2\n\tmovw %%fs, %3\n\tmovw %%gs, %4\n\tmovw %%ss, %5"
                         : "=r"(cs), "=r"(ds), "=r"(es), "=r"(fs), "=r"(gs), "=r"(ss));
        tf = (struct trap_frame){.gs = gs, .fs = fs, .es = es, .ds = ds, .esi = w, .edi = w + 0x100u, .eax = 0xaabbccddu,
                                 .vector = 14, .err = 6, .eip = (uint32_t)(uintptr_t)unit_code, .cs = cs, .eflags = 0x202u,
                                 .user_esp = (uint32_t)(uintptr_t)&unit_memory, .user_ss = ss};
        nops = 0;
        ok = ok && user_trap_execute((const struct uaddr *)(const void *)&unit_memory, &tf, w + 0x10u, &tw, &r) &&
             tf.eip == (uint32_t)(uintptr_t)unit_code + 3u && window_stores() == 1u && !memcmp(device + 0x10, "\xdd\xcc\xbb\xaa", 4);
        user_trap_host_fpu(NULL, NULL, NULL);
        user_trap_host_osfxsr = 1;
        if (!ok) failures++;
        fprintf(stderr, "  %-34s %s eip=+%u window_stores=%u\n", form ? "burst: fxsave (no OSFXSR) after a store"
                : "burst: maskmovdqu after a store", ok ? "ok" : "MISMATCH",
                (unsigned)(tf.eip - (uint32_t)(uintptr_t)unit_code), window_stores());
    }
}

int main(int argc, char **argv)
{
    const char *only = argc > 1 ? argv[1] : NULL;
    detect();
    ldt_install();
    window = mmap(NULL, AREA, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    ram_a = mmap(NULL, AREA, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    ram_b = mmap(NULL, AREA, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    ram_ro = mmap(NULL, 2 * AREA, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    fresh = mmap(NULL, 3 * AREA, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    edge = mmap(NULL, 3 * AREA, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (window == MAP_FAILED || ram_a == MAP_FAILED || ram_b == MAP_FAILED || ram_ro == MAP_FAILED || fresh == MAP_FAILED ||
        edge == MAP_FAILED ||
        mprotect(ram_ro + AREA, AREA, PROT_READ)) { perror("mmap"); return 1; }
    user_trap_host_install(resolve, NULL);
    user_trap_host_fallback = fallback;
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = other_signal;
    sa.sa_flags = SA_SIGINFO;
    user_trap_host_chain_trap(native_trap);
    sigaction(SIGFPE, &sa, NULL);
    sigaction(SIGILL, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);
    unsigned skipped = 0, executed = 0;
    stepped_cases = 0;
    static uint8_t image[AREA], native_a[AREA], native_b[AREA];
    for (unsigned k = 0; k < sizeof(table) / sizeof(*table); k++) {
        const struct tcase *c = &table[k];
        if (c->feature != NONE && !(features & (1u << c->feature))) { skipped++; continue; }
        if (only && strcmp(only, c->name)) continue;
        cases++;
        struct state n, t;
        /* the same bytes in A for both runs: an FXSAVE image for FXRSTOR,
         * an x87 environment for FLDENV */
        fill(image);
        if (c->snippet == snip_fxrstor) { initial(&n, c, 0, 0); memcpy(image + 0x200, n.fx, 512); }
        if (c->snippet == snip_fldenv)
            __asm__ volatile("fninit\n\tfld1\n\tfldz\n\tfnstenv %0\n\tfninit" : "=m"(*(uint8_t(*)[28])(image + 0x300)));
        memcpy(ram_a, image, AREA); fill(ram_b);
        initial(&n, c, (uint32_t)(uintptr_t)ram_a, (uint32_t)(uintptr_t)ram_b);
        int vn = run(&n, c->snippet);
        memcpy(native_a, ram_a, AREA); memcpy(native_b, ram_b, AREA);
        memcpy(device, image, AREA); fill(ram_b);
        initial(&t, c, (uint32_t)(uintptr_t)window, (uint32_t)(uintptr_t)ram_b);
        const struct user_trap_host_stats native_stats = user_trap_host_stats;
        nops = 0;
        uint64_t resumed = user_trap_host_stats.resumed, stepped = user_trap_host_stats.stepped;
        uint64_t faults = user_trap_host_stats.faults;
        user_trap_host_stats.max_operands = 0;
        if (c->areas & NOXS) user_trap_host_osxsave = 0;
        int vt = run(&t, c->snippet);
        user_trap_host_osxsave = -1;
        /* Part 13 (review r1 finding 3): the worst case per executor call */
        if (user_trap_host_stats.max_operands > USER_TRAP_ELEMENTS && !(c->areas & WIDE)) {
            fprintf(stderr, "  %s: %u window operands in one call (budget %u)\n", c->name,
                    user_trap_host_stats.max_operands, USER_TRAP_ELEMENTS);
            failures++;
        }
        /* Part 14 (review r2 finding 3, accepted exception): an indivisible
         * form (FXSAVE/FXRSTOR, FNSAVE/FRSTOR) stays within 72 operands,
         * 4,752 us of PCI cycles, under the 5 ms kernel limit */
        if (user_trap_host_stats.max_operands > USER_TRAP_INDIVISIBLE) {
            fprintf(stderr, "  %s: %u window operands in one call (indivisible bound %u)\n", c->name,
                    user_trap_host_stats.max_operands, USER_TRAP_INDIVISIBLE);
            failures++;
        }
        if (user_trap_host_stats.max_operands > wide_max) wide_max = user_trap_host_stats.max_operands;
        if (!strncmp(c->name, "budget:", 7) && user_trap_host_stats.faults - faults < c->ecx / USER_TRAP_ELEMENTS) {
            fprintf(stderr, "  %s: %llu faults for %u iterations\n", c->name,
                    (unsigned long long)(user_trap_host_stats.faults - faults), c->ecx);
            failures++;
        }
        CHECK(!user_trap_step_window());   /* nothing left armed */
        bool via_step = user_trap_host_stats.stepped > stepped;
        if (c->window_vector >= 0) {
            /* 14: the documented gap, the instruction is not executed;
             * otherwise the exception the rule raises (NOXS: #UD) */
            bool ok = vt == c->window_vector && (c->window_vector != 14 || vn == -1);
            CHECK(ok);
            fprintf(stderr, "  %-34s %s vector=%d native=%d (%s)\n", c->name, ok ? "ok" : "MISMATCH", vt, vn,
                    c->window_vector == 14 ? "fault delivered, not executed" : "raised");
            continue;
        }
        executed += user_trap_host_stats.resumed > resumed;
        stepped_cases += via_step;
        if ((c->areas & STEP) && !via_step) {
            fprintf(stderr, "  %s: expected the single-step executor\n", c->name);
            failures++;
        }
        if (c->areas & REC) {
            /* a fault outside the window after the instruction: the same
             * frame (EIP, ESP, the far call's pushed words) */
            const struct user_trap_host_stats *ns = &native_stats, *ts = &user_trap_host_stats;
            if (ns->fault_eip != ts->fault_eip || ns->fault_esp != ts->fault_esp || ns->fault_stack != ts->fault_stack ||
                ns->fault_address != ts->fault_address) {
                fprintf(stderr, "  %s: fault frame native eip %08x esp %08x [esp] %08x cr2 %08x trapped %08x %08x %08x %08x\n",
                        c->name, ns->fault_eip, ns->fault_esp, ns->fault_stack, ns->fault_address, ts->fault_eip,
                        ts->fault_esp, ts->fault_stack, ts->fault_address);
                failures++;
            }
        }
        if (vt == 14 && !(c->areas & REC)) fprintf(stderr, "  %s: not executed (status %d error %d)\n", c->name,
                              user_trap_host_stats.last_status, user_trap_host_stats.last_error);
        bool ok = vn == vt;
        if (!ok) fprintf(stderr, "  %s: vector native %d trapped %d\n", c->name, vn, vt);
        if (ok && vn == -1) ok = equal_state(c, &n, &t, (uint32_t)(uintptr_t)ram_a);
        if (memcmp(native_a, device, AREA)) {
            for (unsigned i = 0; i < AREA; i++) if (native_a[i] != device[i]) {
                fprintf(stderr, "  %s: area A byte 0x%x native %02x trapped %02x\n", c->name, i, native_a[i], device[i]);
                break;
            }
            ok = false;
        }
        if (memcmp(native_b, ram_b, AREA)) { fprintf(stderr, "  %s: area B differs\n", c->name); ok = false; }
        /* operand widths: 1, 2 or 4 bytes, inside the window */
        for (unsigned i = 0; i < nops; i++) CHECK(ops[i].bytes == 1 || ops[i].bytes == 2 || ops[i].bytes == 4);
        /* ARPL writes its destination only with ZF set (a device sees no
         * write cycle otherwise) */
        if (c->snippet == snip_arpl_keep) CHECK(nops == 1 && !ops[0].store);
        if (c->snippet == snip_arpl_adjust)
            CHECK(nops == 2 && !ops[0].store && ops[1].store && ops[1].offset == 0x1c8 && ops[1].bytes == 2);
        if (!ok) failures++;
        fprintf(stderr, "  %-34s %s vector=%d operands=%u max/call=%u%s\n", c->name, ok ? "ok" : "MISMATCH", vt, nops,
                user_trap_host_stats.max_operands, via_step ? " stepped" : "");
    }
    /* the width rule on a few exact logs */
    {
        const struct tcase st = {"log", snip_st32_mis, SA, 0, 0, 0x11223344, 0, 0, NONE, -1};
        struct state s;
        fill(device);
        initial(&s, &st, (uint32_t)(uintptr_t)window, (uint32_t)(uintptr_t)ram_b);
        nops = 0;
        CHECK(run(&s, snip_st32_mis) == -1);
        CHECK(nops == 1 && ops[0].offset == 0x122 && ops[0].bytes == 4 && ops[0].store);
        const struct tcase add = {"log", snip_add_rmw, SA, 0, 0, 1, 0, 0, NONE, -1};
        initial(&s, &add, (uint32_t)(uintptr_t)window, (uint32_t)(uintptr_t)ram_b);
        nops = 0;
        CHECK(run(&s, snip_add_rmw) == -1);
        CHECK(nops == 2 && !ops[0].store && ops[1].store && ops[0].bytes == 4 && ops[1].offset == 0x110);
        const struct tcase fl = {"log", snip_fldl, SA, 0, 0, 0, 0, 0, NONE, -1};
        initial(&s, &fl, (uint32_t)(uintptr_t)window, (uint32_t)(uintptr_t)ram_b);
        nops = 0;
        CHECK(run(&s, snip_fldl) == -1);
        CHECK(nops == 2 && ops[0].offset == 0x118 && ops[0].bytes == 4 && ops[1].offset == 0x11c);
    }
    if (!only) {
        debug_tests();
        hide_show_tests();
        unit_checks();
        part13_tests();
        part14_tests();
        part15_tests();
        part16_tests();
    }
    user_trap_host_remove();
    fprintf(stderr, "user-trap: %d cases (%u resumed through the executor, %u through the single-step executor, "
            "%u skipped for CPU features), faults=%llu instructions=%llu operands=%llu extended=%llu stepped=%llu "
            "completed=%llu cancelled=%llu debugs=%llu\n", cases, executed, stepped_cases, skipped,
            (unsigned long long)user_trap_host_stats.faults, (unsigned long long)user_trap_host_stats.instructions,
            (unsigned long long)user_trap_host_stats.operands, (unsigned long long)user_trap_host_stats.extended,
            (unsigned long long)user_trap_host_stats.stepped, (unsigned long long)user_trap_host_stats.completed,
            (unsigned long long)user_trap_host_stats.cancelled, (unsigned long long)user_trap_host_stats.debugs);
    fprintf(stderr, "user-trap: largest call %u window operands (budget %u, indivisible bound %u)\n", wide_max,
            USER_TRAP_ELEMENTS, USER_TRAP_INDIVISIBLE);
    if (failures) { fprintf(stderr, "user-trap: FAIL (%d)\n", failures); return 1; }
    fprintf(stderr, "user-trap: PASS\n");
    return 0;
}
