/* SPDX-License-Identifier: GPL-2.0-only
 * fx-tdfxfin Part 11: the host equivalent of the kernel's trapped-window
 * path for i386 test processes. In CiukiOS a driver leaves the window
 * reserved without access; the page fault reaches arch/trap.c, the display
 * add-in's user_fault hook resolves the window and vm/user_trap.c executes
 * the instruction. Here the window is PROT_NONE; the SIGSEGV handler builds
 * the same trap frame (vector 14, the page-fault error code and the user
 * registers of the Linux i386 signal frame), runs the same executor, and
 * sigreturn installs the resulting registers, flags and FPU/SSE state.
 *
 * Platform services of user_trap.c, as the kernel supplies them:
 *  - ua_user_read/ua_user_write: the process's own memory with its own
 *    permissions (process_vm_readv/writev fail on PROT_NONE or read-only
 *    pages as the kernel's user page walk does);
 *  - arch_user_segment: Linux's i386 user selectors (flat code and data,
 *    the glibc TLS segment in GS);
 *  - the FPU image: the signal frame's FNSAVE header and FXSAVE area
 *    (arch/x86/kernel/fpu/signal.c: ia32 frames carry both; sigreturn
 *    takes the x87 part from the header and MXCSR/XMM from the FXSAVE
 *    area, and XRSTOR honours the XSAVE header's XSTATE_BV);
 *  - arch_user_system: 0 (the instruction is not executed; no test uses
 *    SGDT/SIDT/SLDT/STR/SMSW in a window).
 * The differential test (user_trap_test.c) calls user_trap_execute
 * directly; user_trap_host_fpu points the services at its own images. */
#define _GNU_SOURCE
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/uio.h>
#include <ucontext.h>
#include <unistd.h>
#include <ciuki/arch.h>
#include "user_trap_host.h"

struct uaddr;
int ua_user_read(const struct uaddr *u, void *dst, uint32_t src, uint32_t bytes);
int ua_user_write(const struct uaddr *u, uint32_t dst, const void *src, uint32_t bytes);
void user_trap_host_fpu(uint8_t *fsave, uint8_t *fx, uint8_t *xsave_header);

struct user_trap_host_stats user_trap_host_stats;
static user_trap_host_resolve resolver;
static void *resolver_ctx;
static uint8_t *cur_fsave, *cur_fx, *cur_xsave;   /* FNSAVE header, FXSAVE area, XSAVE header or NULL */
static const char process_memory;                  /* the non-NULL uaddr user_trap_execute requires */

int ua_user_read(const struct uaddr *u, void *dst, uint32_t src, uint32_t bytes)
{
    (void)u;
    if (!bytes) return 0;
    struct iovec local = {dst, bytes}, remote = {(void *)(uintptr_t)src, bytes};
    return process_vm_readv(getpid(), &local, 1, &remote, 1, 0) == (ssize_t)bytes ? 0 : -1;
}
int ua_user_write(const struct uaddr *u, uint32_t dst, const void *src, uint32_t bytes)
{
    (void)u;
    if (!bytes) return 0;
    struct iovec local = {(void *)src, bytes}, remote = {(void *)(uintptr_t)dst, bytes};
    return process_vm_writev(getpid(), &local, 1, &remote, 1, 0) == (ssize_t)bytes ? 0 : -1;
}

static uint16_t sel_of(const char *which)
{
    uint16_t s = 0;
    if (which[0] == 'c') __asm__ volatile("movw %%cs, %0" : "=r"(s));
    else if (which[0] == 'd') __asm__ volatile("movw %%ds, %0" : "=r"(s));
    else if (which[0] == 'g') __asm__ volatile("movw %%gs, %0" : "=r"(s));
    return s;
}
int arch_user_segment(uint16_t selector, uint32_t *base, uint32_t *limit, uint8_t *type)
{
    if (!(selector & ~3u) || (selector & 4u) || (selector & 3u) != 3u) return -1;
    uint8_t t;
    uint32_t b = 0;
    if (selector == sel_of("cs")) t = 0xb;                  /* execute/read, accessed */
    else if (selector == sel_of("ds")) t = 0x3;             /* read/write, accessed */
    else if (selector == sel_of("gs")) {
        __asm__ volatile("movl %%gs:0, %0" : "=r"(b));      /* glibc i386 TCB self pointer */
        t = 0x3;
    } else return -1;
    if (base) *base = b;
    if (limit) *limit = 0xffffffffu;
    if (type) *type = t;
    return 0;
}
int arch_user_system(unsigned which, bool operand16, uint8_t out[6])
{
    (void)which; (void)operand16; (void)out;
    return 0;
}

static void fx_to_fsave(const uint8_t *fx, uint8_t fsave[108])
{
    uint8_t buf[512] __attribute__((aligned(16)));
    memcpy(buf, fx, 512);
    __asm__ volatile("fxrstor %0\n\tfnsave %1" : : "m"(*(uint8_t(*)[512])buf), "m"(*(uint8_t(*)[108])fsave) : "memory");
}
static void xsave_mark(void)
{
    /* A component whose XSTATE_BV bit is clear is initialised by XRSTOR,
     * not loaded: the image was just written, so both are loaded. */
    if (cur_xsave) { uint64_t bv; memcpy(&bv, cur_xsave, 8); bv |= 3u; memcpy(cur_xsave, &bv, 8); }
}
bool arch_user_fpu_export(uint8_t *image)
{
    if (cur_fx) { memcpy(image, cur_fx, 512); return true; }
    memcpy(image, cur_fsave, 108);
    return false;
}
void arch_user_fpu_import(const uint8_t *image)
{
    if (!cur_fx) { memcpy(cur_fsave, image, 108); return; }
    memcpy(cur_fx, image, 464);           /* 464-511: the kernel's software bytes */
    fx_to_fsave(cur_fx, cur_fsave);
    xsave_mark();
}
/* The processor's own FNSAVE image, as the kernel's fpu_signal_export makes
 * it: the signal frame's header is Linux's conversion (convert_from_fxsr
 * puts the frame's CS and DS in FCS/FOS, which a processor that deprecates
 * them, CPUID.(EAX=07H):EBX[13], stores as zero). */
void arch_user_x87_export(uint8_t *state)
{
    if (cur_fx) fx_to_fsave(cur_fx, state);
    else memcpy(state, cur_fsave, 108);
}
void arch_user_x87_import(const uint8_t *state)
{
    memcpy(cur_fsave, state, 108);
    if (!cur_fx) return;
    uint8_t buf[512] __attribute__((aligned(16)));
    memcpy(buf, cur_fx, 512);
    __asm__ volatile("fxrstor %0\n\tfrstor %1\n\tfxsave %0" : "+m"(*(uint8_t(*)[512])buf)
                     : "m"(*(const uint8_t(*)[108])state) : "memory");
    memcpy(cur_fx, buf, 464);
    xsave_mark();
}
uint32_t arch_user_fpu_enter(void) { return 0; }
void arch_user_fpu_leave(uint32_t token) { (void)token; }
unsigned arch_user_simd(void) { return cur_fx ? 3u : 0u; }
uint32_t arch_user_mxcsr_mask(void)
{
    uint32_t mask = 0;
    if (cur_fx) memcpy(&mask, cur_fx + 28, 4);
    return mask ? mask : 0xffbfu;
}
void user_trap_host_fpu(uint8_t *fsave, uint8_t *fx, uint8_t *xsave_header)
{
    cur_fsave = fsave; cur_fx = fx; cur_xsave = xsave_header;
}

void (*user_trap_host_fallback)(int vector);
static void give_up(const char *why, const ucontext_t *uc, uint32_t address, int vector)
{
    const greg_t *g = uc->uc_mcontext.gregs;
    if (user_trap_host_fallback) user_trap_host_fallback(vector);
    fprintf(stderr, "user_trap_host: %s address=%08x eip=%08x err=%x eax=%08x ecx=%08x edx=%08x ebx=%08x esi=%08x "
            "edi=%08x vector=%d status=%d error=%d\n", why, address, (unsigned)g[REG_EIP], (unsigned)g[REG_ERR],
            (unsigned)g[REG_EAX], (unsigned)g[REG_ECX], (unsigned)g[REG_EDX], (unsigned)g[REG_EBX],
            (unsigned)g[REG_ESI], (unsigned)g[REG_EDI], user_trap_host_stats.last_vector,
            user_trap_host_stats.last_status, user_trap_host_stats.last_error);
    signal(SIGSEGV, SIG_DFL);             /* the instruction faults again: the default action */
}

static void handler(int sig, siginfo_t *si, void *ctx)
{
    (void)sig;
    ucontext_t *uc = ctx;
    greg_t *g = uc->uc_mcontext.gregs;
    uint32_t address = (uint32_t)(uintptr_t)si->si_addr;
    struct user_trap_window w;
    if (!resolver || !resolver(resolver_ctx, address, &w)) { give_up("fault outside a window", uc, address, (int)g[REG_TRAPNO]); return; }
    uint8_t *fsave = (uint8_t *)uc->uc_mcontext.fpregs, *fx = NULL, *xs = NULL;
    uint16_t magic;
    memcpy(&magic, fsave + 110, 2);
    if (magic == 0) {                      /* X86_FXSR_MAGIC: FXSAVE area follows the header */
        fx = fsave + 112;
        uint32_t magic1;
        memcpy(&magic1, fx + 464, 4);
        if (magic1 == 0x46505853u) xs = fx + 512;          /* FP_XSTATE_MAGIC1: XSAVE header */
    }
    user_trap_host_fpu(fsave, fx, xs);
    struct trap_frame tf = {
        .gs = (uint32_t)g[REG_GS], .fs = (uint32_t)g[REG_FS], .es = (uint32_t)g[REG_ES], .ds = (uint32_t)g[REG_DS],
        .edi = (uint32_t)g[REG_EDI], .esi = (uint32_t)g[REG_ESI], .ebp = (uint32_t)g[REG_EBP],
        .ebx = (uint32_t)g[REG_EBX], .edx = (uint32_t)g[REG_EDX], .ecx = (uint32_t)g[REG_ECX], .eax = (uint32_t)g[REG_EAX],
        .vector = 14, .err = (uint32_t)g[REG_ERR], .eip = (uint32_t)g[REG_EIP], .cs = (uint32_t)g[REG_CS],
        .eflags = (uint32_t)g[REG_EFL], .user_esp = (uint32_t)g[REG_ESP], .user_ss = (uint32_t)g[REG_SS]};
    struct user_trap_result r;
    user_trap_host_stats.faults++;
    bool done = user_trap_execute((const struct uaddr *)(const void *)&process_memory, &tf, address, &w, &r);
    user_trap_host_stats.instructions += r.instructions;
    user_trap_host_stats.operands += r.operands;
    user_trap_host_stats.extended += r.extended;
    user_trap_host_stats.last_vector = (int)tf.vector;
    user_trap_host_stats.last_status = r.status;
    user_trap_host_stats.last_error = r.error;
    user_trap_host_fpu(NULL, NULL, NULL);
    if (!done) { give_up(tf.vector == 14 ? "not executed" : "exception raised", uc, address, (int)tf.vector); return; }
    if (!r.instructions && !r.elements) {   /* resumed without retiring anything: it would fault forever */
        give_up("no progress", uc, address, 14);
        return;
    }
    user_trap_host_stats.resumed++;
    g[REG_GS] = tf.gs; g[REG_FS] = tf.fs; g[REG_ES] = tf.es; g[REG_DS] = tf.ds;
    g[REG_EDI] = tf.edi; g[REG_ESI] = tf.esi; g[REG_EBP] = tf.ebp; g[REG_EBX] = tf.ebx;
    g[REG_EDX] = tf.edx; g[REG_ECX] = tf.ecx; g[REG_EAX] = tf.eax;
    g[REG_EIP] = tf.eip; g[REG_EFL] = tf.eflags; g[REG_ESP] = tf.user_esp;
}

void user_trap_host_install(user_trap_host_resolve resolve, void *ctx)
{
    resolver = resolve;
    resolver_ctx = ctx;
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = handler;
    sa.sa_flags = SA_SIGINFO;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGSEGV, &sa, NULL)) { perror("user_trap_host: sigaction"); abort(); }
}
void user_trap_host_remove(void)
{
    resolver = NULL;
    signal(SIGSEGV, SIG_DFL);
}
