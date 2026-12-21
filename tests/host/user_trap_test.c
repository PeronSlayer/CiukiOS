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
 * listed as such: the trapped run reports vector 14 (fault delivered). */
#define _GNU_SOURCE
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <cpuid.h>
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
        "movl %edi, 20(%eax)\nmovl %ebp, 24(%eax)\nfxsave 32(%eax)\n"
        "addl $4, %esp\npopl %edi\npopl %esi\npopl %ebx\npopl %ebp\nret\n");

/* area use: ESI/EDI point into A or B */
enum { SA = 1, SB = 2, DA = 4, DB = 8 };
#define F_ALL 0x8d5u                       /* OF SF ZF AF PF CF */
struct tcase { const char *name; void (*snippet)(void); unsigned areas; uint32_t flags; uint32_t eax, ebx, ecx, edx;
               unsigned feature; int window_vector; };
enum { NONE, MMX, SSE, SSE2, SSE3, POPCNT, BMI1, ABM };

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
    {"fxsave", snip_fxsave, SA, 0, 0, 0, 0, 0, SSE, -1},
    {"fxrstor", snip_fxrstor, SA, 0, 0, 0, 0, 0, SSE, -1},
    {"maskmovq", snip_maskmovq, DA, 0, 0, 0, 0, 0, SSE, -1},
    {"maskmovdqu", snip_maskmovdqu, DA, 0, 0, 0, 0, 0, SSE2, -1},
    {"clflush", snip_clflush, SA, 0, 0, 0, 0, 0, SSE2, -1},
    /* no executor: the original fault is delivered */
    {"paddb mm, m64 (not executed)", snip_paddb_mem, SA, 0, 0, 0, 0, 0, MMX, 14},
    {"addps xmm, m128 (not executed)", snip_addps_mem, SA, 0, 0, 0, 0, 0, SSE, 14},
};

#define AREA 4096u
static uint8_t *window, *ram_a, *ram_b, device[AREA];
struct op { uint32_t offset; unsigned bytes; bool store; };
static struct op ops[512];
static unsigned nops;
static int operand(void *ctx, uint32_t offset, unsigned bytes, bool store, uint32_t *value)
{
    (void)ctx;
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
static void other_signal(int sig, siginfo_t *si, void *ctx)
{
    (void)sig; (void)si;
    fallback((int)((ucontext_t *)ctx)->uc_mcontext.gregs[REG_TRAPNO]);
}

static int run(struct state *s, void (*snippet)(void))
{
    raised = -1;
    user_trap_target = snippet;
    if (!sigsetjmp(recover, 1)) user_trap_run(s);
    return raised;
}

static unsigned features;
static void detect(void)
{
    unsigned a, b, c, d;
    __get_cpuid(1, &a, &b, &c, &d);
    if (d & (1u << 23)) features |= 1u << MMX;
    if (d & (1u << 25)) features |= 1u << SSE;
    if (d & (1u << 26)) features |= 1u << SSE2;
    if (c & 1u) features |= 1u << SSE3;
    if (c & (1u << 23)) features |= 1u << POPCNT;
    if (__get_cpuid_count(7, 0, &a, &b, &c, &d) && (b & (1u << 3))) features |= 1u << BMI1;
    if (__get_cpuid(0x80000001u, &a, &b, &c, &d) && (c & (1u << 5))) features |= 1u << ABM;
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
    /* x87: 1.0, pi, two values; MMX/XMM patterns; MXCSR default */
    uint8_t fx[512] __attribute__((aligned(16))) = {0};
    __asm__ volatile("fninit\n\tfld1\n\tfldpi\n\tfxsave %0" : "=m"(*(uint8_t(*)[512])fx));
    for (unsigned r = 0; r < 8; r++)
        for (unsigned i = 0; i < 16; i++) fx[160 + 16 * r + i] = (uint8_t)(0x31 * (r + 1) + i * 3);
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

int main(int argc, char **argv)
{
    const char *only = argc > 1 ? argv[1] : NULL;
    detect();
    window = mmap(NULL, AREA, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    ram_a = mmap(NULL, AREA, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    ram_b = mmap(NULL, AREA, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (window == MAP_FAILED || ram_a == MAP_FAILED || ram_b == MAP_FAILED) { perror("mmap"); return 1; }
    user_trap_host_install(resolve, NULL);
    user_trap_host_fallback = fallback;
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = other_signal;
    sa.sa_flags = SA_SIGINFO;
    sigaction(SIGFPE, &sa, NULL);
    sigaction(SIGILL, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);
    unsigned skipped = 0, executed = 0;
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
        nops = 0;
        uint64_t resumed = user_trap_host_stats.resumed;
        int vt = run(&t, c->snippet);
        if (c->window_vector >= 0) {
            /* the documented gap: the instruction is not executed */
            CHECK(vt == c->window_vector && vn == -1);
            fprintf(stderr, "  %-34s %s vector=%d (fault delivered, not executed)\n", c->name,
                    vt == c->window_vector ? "ok" : "MISMATCH", vt);
            continue;
        }
        executed += user_trap_host_stats.resumed > resumed;
        if (vt == 14) fprintf(stderr, "  %s: not executed (status %d error %d)\n", c->name,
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
        if (!ok) failures++;
        fprintf(stderr, "  %-34s %s vector=%d operands=%u\n", c->name, ok ? "ok" : "MISMATCH", vt, nops);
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
    user_trap_host_remove();
    fprintf(stderr, "user-trap: %d cases (%u resumed through the executor, %u skipped for CPU features), "
            "faults=%llu instructions=%llu operands=%llu extended=%llu\n", cases, executed, skipped,
            (unsigned long long)user_trap_host_stats.faults, (unsigned long long)user_trap_host_stats.instructions,
            (unsigned long long)user_trap_host_stats.operands, (unsigned long long)user_trap_host_stats.extended);
    if (failures) { fprintf(stderr, "user-trap: FAIL (%d)\n", failures); return 1; }
    fprintf(stderr, "user-trap: PASS\n");
    return 0;
}
