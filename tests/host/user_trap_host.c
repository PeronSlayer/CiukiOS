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
 *    SGDT/SIDT/SLDT/STR/SMSW in a window);
 *  - Part 12, the single-step executor: arch_user_step maps the thread's
 *    scratch (read/write/execute pages), the SIGSEGV handler arms the copy
 *    (EIP and EFLAGS.TF in the signal frame), the SIGTRAP of its single
 *    step (si_code TRAP_TRACE: DR6.BS) runs user_trap_step_finish, and any
 *    other signal while it is armed cancels it (user_trap_host_cancel)
 *    before the exception is reported; arch_user_alignment is Linux's
 *    CR0.AM (set); arch_user_breakpoints reports the test's breakpoints
 *    (user_trap_host_dr7/dr), whose native twin is a perf_event hardware
 *    breakpoint. Linux keeps EFLAGS.AC set in a signal handler, so every
 *    handler is entered through a stub that clears it first.
 * The differential test (user_trap_test.c) calls user_trap_execute
 * directly; user_trap_host_fpu points the services at its own images. */
#define _GNU_SOURCE
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/uio.h>
#include <ucontext.h>
#include <unistd.h>
#include <ciuki/arch.h>
#include "user_trap_host.h"

struct uaddr;
int ua_user_read(const struct uaddr *u, void *dst, uint32_t src, uint32_t bytes);
int ua_user_write(const struct uaddr *u, uint32_t dst, const void *src, uint32_t bytes);
bool ua_range(const struct uaddr *u, uint32_t address, uint32_t bytes, uint32_t prot);
int ua_user_read_resident(const struct uaddr *u, void *dst, uint32_t src, uint32_t bytes);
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
/* Part 13: a resident page's bytes (the kernel reads only frames already
 * paged in; here mincore's residency, then the process's permissions). */
int ua_user_read_resident(const struct uaddr *u, void *dst, uint32_t src, uint32_t bytes)
{
    if (bytes > 256u) return -1;
    for (uint32_t page = src & ~4095u; bytes && page <= src + bytes - 1u; page += 4096u) {
        unsigned char in = 0;
        if (mincore((void *)(uintptr_t)page, 4096, &in) || !(in & 1u)) return -1;
        if (page + 4096u < page) break;
    }
    return ua_user_read(u, dst, src, bytes);
}
/* Part 13: the kernel's extent permission check, here the process's own
 * page permissions: readable when process_vm_readv reads the range,
 * writable when process_vm_writev writes the bytes it read back unchanged
 * (the test processes are single-threaded while the executor runs). */
bool ua_range(const struct uaddr *u, uint32_t address, uint32_t bytes, uint32_t prot)
{
    uint8_t chunk[256];
    for (uint32_t done = 0; done < bytes;) {
        uint32_t n = bytes - done > sizeof(chunk) ? (uint32_t)sizeof(chunk) : bytes - done;
        if (ua_user_read(u, chunk, address + done, n)) return false;
        if ((prot & 2u) && ua_user_write(u, address + done, chunk, n)) return false;
        done += n;
    }
    return true;
}

static uint16_t sel_of(const char *which)
{
    uint16_t s = 0;
    if (which[0] == 'c') __asm__ volatile("movw %%cs, %0" : "=r"(s));
    else if (which[0] == 'd') __asm__ volatile("movw %%ds, %0" : "=r"(s));
    else if (which[0] == 'g') __asm__ volatile("movw %%gs, %0" : "=r"(s));
    return s;
}
/* Part 13 (review r1 finding 8): the descriptor, whatever the selector's
 * RPL; -2 for user_trap_host_absent, a DPL3 data descriptor reported not
 * present (Linux has none to test #NP/#SS with). */
uint16_t user_trap_host_absent;
int arch_user_segment(uint16_t selector, uint32_t *base, uint32_t *limit, uint8_t *type)
{
    if (!(selector & ~3u) || (selector & 4u)) return -1;
    uint8_t t;
    uint32_t b = 0;
    uint16_t index = selector & 0xfff8u;
    if (index == (sel_of("cs") & 0xfff8u)) t = 0xb;           /* execute/read, accessed */
    else if (index == (sel_of("ds") & 0xfff8u)) t = 0x3;      /* read/write, accessed */
    else if (index == (sel_of("gs") & 0xfff8u)) {
        __asm__ volatile("movl %%gs:0, %0" : "=r"(b));      /* glibc i386 TCB self pointer */
        t = 0x3;
    } else if (user_trap_host_absent && index == (user_trap_host_absent & 0xfff8u)) t = 0x3;
    else return -1;
    if (base) *base = b;
    if (limit) *limit = 0xffffffffu;
    if (type) *type = t;
    return user_trap_host_absent && index == (user_trap_host_absent & 0xfff8u) ? -2 : 0;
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
/* CR4.OSXSAVE (bit 2): Linux sets it where XSAVE exists; a test reports
 * CiukiOS's (clear) through user_trap_host_osxsave = 0. */
int user_trap_host_osxsave = -1;
unsigned arch_user_simd(void)
{
    unsigned osxsave = 0;
    if (user_trap_host_osxsave >= 0) osxsave = (unsigned)user_trap_host_osxsave;
    else { unsigned a, b, c, d; __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1), "c"(0));
           osxsave = (c >> 27) & 1u; }
    return (cur_fx ? 3u : 0u) | (osxsave ? 4u : 0u);
}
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

/* Part 12 platform services */
static struct user_trap_step step_record;
struct user_trap_step *arch_user_step(bool create)
{
    if (!step_record.scratch && create) {
        void *p = mmap(NULL, USER_TRAP_SCRATCH, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (p == MAP_FAILED) return NULL;
        step_record.scratch = (uint32_t)(uintptr_t)p;
    }
    return step_record.scratch || create ? &step_record : NULL;
}
uint32_t user_trap_host_scratch(void) { return step_record.scratch; }
bool arch_user_alignment(void) { return true; }
uint32_t user_trap_host_dr7, user_trap_host_dr[4];
uint32_t arch_user_breakpoints(uint32_t address[4])
{
    for (unsigned i = 0; i < 4; i++) address[i] = user_trap_host_dr[i];
    return user_trap_host_dr7;
}
static uint32_t host_dr6;
uint32_t arch_user_dr6_take(void) { uint32_t v = host_dr6; host_dr6 = 0; return v; }
void arch_user_dr6_report(uint32_t dr6) { user_trap_host_stats.dr6 = dr6; }
void (*user_trap_host_debug)(struct trap_frame *tf, uint32_t dr6);
void (*user_trap_host_return)(struct trap_frame *tf);

void (*user_trap_host_fallback)(int vector);
static void give_up(const char *why, const ucontext_t *uc, uint32_t address, int vector)
{
    const greg_t *g = uc->uc_mcontext.gregs;
    user_trap_host_stats.fault_eip = (uint32_t)g[REG_EIP];
    user_trap_host_stats.fault_esp = (uint32_t)g[REG_ESP];
    user_trap_host_stats.fault_address = address;
    user_trap_host_stats.fault_err = (uint32_t)g[REG_ERR];
    user_trap_host_stats.fault_ecx = (uint32_t)g[REG_ECX];
    user_trap_host_stats.fault_esi = (uint32_t)g[REG_ESI];
    user_trap_host_stats.fault_edi = (uint32_t)g[REG_EDI];
    if (ua_user_read(NULL, &user_trap_host_stats.fault_stack, (uint32_t)g[REG_ESP], 4))
        user_trap_host_stats.fault_stack = 0;
    if (user_trap_host_fallback) user_trap_host_fallback(vector);
    fprintf(stderr, "user_trap_host: %s address=%08x eip=%08x err=%x eax=%08x ecx=%08x edx=%08x ebx=%08x esi=%08x "
            "edi=%08x vector=%d status=%d error=%d\n", why, address, (unsigned)g[REG_EIP], (unsigned)g[REG_ERR],
            (unsigned)g[REG_EAX], (unsigned)g[REG_ECX], (unsigned)g[REG_EDX], (unsigned)g[REG_EBX],
            (unsigned)g[REG_ESI], (unsigned)g[REG_EDI], user_trap_host_stats.last_vector,
            user_trap_host_stats.last_status, user_trap_host_stats.last_error);
    signal(SIGSEGV, SIG_DFL);             /* the instruction faults again: the default action */
}

static void frame_in(struct trap_frame *tf, const greg_t *g, uint32_t vector)
{
    *tf = (struct trap_frame){
        .gs = (uint32_t)g[REG_GS], .fs = (uint32_t)g[REG_FS], .es = (uint32_t)g[REG_ES], .ds = (uint32_t)g[REG_DS],
        .edi = (uint32_t)g[REG_EDI], .esi = (uint32_t)g[REG_ESI], .ebp = (uint32_t)g[REG_EBP],
        .ebx = (uint32_t)g[REG_EBX], .edx = (uint32_t)g[REG_EDX], .ecx = (uint32_t)g[REG_ECX], .eax = (uint32_t)g[REG_EAX],
        .vector = vector, .err = (uint32_t)g[REG_ERR], .eip = (uint32_t)g[REG_EIP], .cs = (uint32_t)g[REG_CS],
        .eflags = (uint32_t)g[REG_EFL], .user_esp = (uint32_t)g[REG_ESP], .user_ss = (uint32_t)g[REG_SS]};
}
static void frame_out(greg_t *g, const struct trap_frame *tf)
{
    g[REG_GS] = tf->gs; g[REG_FS] = tf->fs; g[REG_ES] = tf->es; g[REG_DS] = tf->ds;
    g[REG_EDI] = tf->edi; g[REG_ESI] = tf->esi; g[REG_EBP] = tf->ebp; g[REG_EBX] = tf->ebx;
    g[REG_EDX] = tf->edx; g[REG_ECX] = tf->ecx; g[REG_EAX] = tf->eax;
    g[REG_EIP] = tf->eip; g[REG_EFL] = tf->eflags; g[REG_ESP] = tf->user_esp;
}
/* proc/signal.c's return path: user_trap_step_hide/show around whatever
 * the return does (a test's user_trap_host_return may change the frame). */
static void return_to_user(greg_t *g, struct trap_frame *tf)
{
    if (user_trap_host_return && user_trap_step_hide(tf)) {
        user_trap_host_return(tf);
        user_trap_step_show(tf);
    }
    frame_out(g, tf);
}
/* A #DB the executor raised: the program's handler sees it and resumes
 * after the instruction (as a SIGTRAP handler returning would). */
static bool deliver_debug(greg_t *g, struct trap_frame *tf, uint32_t dr6)
{
    if (!user_trap_host_debug) return false;
    user_trap_host_stats.debugs++;
    user_trap_host_debug(tf, dr6);
    frame_out(g, tf);
    return true;
}
bool user_trap_host_cancel(void *ctx)
{
    ucontext_t *uc = ctx;
    greg_t *g = uc->uc_mcontext.gregs;
    struct trap_frame tf;
    frame_in(&tf, g, (uint32_t)g[REG_TRAPNO]);
    uint32_t cr2 = 0;
    if (!user_trap_step_cancel(&tf, &cr2)) return false;
    user_trap_host_stats.cancelled++;
    frame_out(g, &tf);
    return true;
}

static void handler_c(int sig, siginfo_t *si, void *ctx)
{
    (void)sig;
    ucontext_t *uc = ctx;
    greg_t *g = uc->uc_mcontext.gregs;
    uint32_t address = (uint32_t)(uintptr_t)si->si_addr;
    if (user_trap_step_window()) {
        /* the copy faulted: the exception belongs to the original instruction */
        user_trap_host_cancel(ctx);
        give_up("copy raised", uc, address, (int)g[REG_TRAPNO]);
        return;
    }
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
    struct trap_frame tf;
    frame_in(&tf, g, 14);
    struct user_trap_result r;
    user_trap_host_stats.faults++;
    bool done = user_trap_execute((const struct uaddr *)(const void *)&process_memory, &tf, address, &w, &r);
    user_trap_host_stats.instructions += r.instructions;
    user_trap_host_stats.operands += r.operands;
    if (r.operands > user_trap_host_stats.max_operands) user_trap_host_stats.max_operands = r.operands;
    user_trap_host_stats.extended += r.extended;
    user_trap_host_stats.stepped += r.stepped == 1;
    user_trap_host_stats.last_vector = (int)tf.vector;
    user_trap_host_stats.last_status = r.status;
    user_trap_host_stats.last_error = r.error;
    user_trap_host_fpu(NULL, NULL, NULL);
    if (!done && tf.vector == 1 && deliver_debug(g, &tf, r.dr6)) return;
    if (!done) {
        /* Part 13: the page fault names the access that faulted (r.cr2,
         * tf.err); a REP's retired elements stay retired */
        if (tf.vector == 14) { frame_out(g, &tf); g[REG_ERR] = tf.err; }
        give_up(tf.vector == 14 ? "not executed" : "exception raised", uc, tf.vector == 14 ? r.cr2 : address,
                (int)tf.vector);
        return;
    }
    if (!r.instructions && !r.elements && !r.stepped) {   /* resumed without retiring anything: it would fault forever */
        give_up("no progress", uc, address, 14);
        return;
    }
    user_trap_host_stats.resumed++;
    return_to_user(g, &tf);
}
/* The single step of an armed copy (arch/trap.c's #DB); any other SIGTRAP
 * (a native perf breakpoint) goes to the test's own handler. */
static struct sigaction previous_trap;
static void trap_c(int sig, siginfo_t *si, void *ctx)
{
    ucontext_t *uc = ctx;
    greg_t *g = uc->uc_mcontext.gregs;
    uint32_t window = user_trap_step_window();
    if (!window) {
        if ((previous_trap.sa_flags & SA_SIGINFO) && previous_trap.sa_sigaction) previous_trap.sa_sigaction(sig, si, ctx);
        return;
    }
    host_dr6 = si->si_code == 2 /* TRAP_TRACE */ ? 0x4000u : 0u;
    struct user_trap_window w, *pw = NULL;
    if (resolver && resolver(resolver_ctx, window, &w)) pw = &w;
    struct trap_frame tf;
    frame_in(&tf, g, 1);
    struct user_trap_result r;
    uint32_t cr2 = 0;
    bool done = user_trap_step_finish((const struct uaddr *)(const void *)&process_memory, &tf, pw, &r, &cr2);
    user_trap_host_stats.instructions += r.instructions;
    user_trap_host_stats.operands += r.operands;
    user_trap_host_stats.last_vector = (int)tf.vector;
    if (done) { user_trap_host_stats.completed++; frame_out(g, &tf); return; }
    if (tf.vector == 1) { user_trap_host_stats.completed++; if (deliver_debug(g, &tf, r.dr6)) return; }
    frame_out(g, &tf);
    give_up("step not completed", uc, cr2, (int)tf.vector);
}
/* Entry stubs: EFLAGS.AC off before any compiled code runs. */
void user_trap_host_segv_entry(int, siginfo_t *, void *);
void user_trap_host_trap_entry(int, siginfo_t *, void *);
void user_trap_host_segv_c(int sig, siginfo_t *si, void *ctx) { handler_c(sig, si, ctx); }
void user_trap_host_trap_c(int sig, siginfo_t *si, void *ctx) { trap_c(sig, si, ctx); }
__asm__(".text\n.globl user_trap_host_segv_entry\nuser_trap_host_segv_entry:\n"
        "pushfl\nandl $0xfffbffff, (%esp)\npopfl\njmp user_trap_host_segv_c\n"
        ".globl user_trap_host_trap_entry\nuser_trap_host_trap_entry:\n"
        "pushfl\nandl $0xfffbffff, (%esp)\npopfl\njmp user_trap_host_trap_c\n");

void user_trap_host_install(user_trap_host_resolve resolve, void *ctx)
{
    resolver = resolve;
    resolver_ctx = ctx;
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = user_trap_host_segv_entry;
    sa.sa_flags = SA_SIGINFO;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGSEGV, &sa, NULL)) { perror("user_trap_host: sigaction"); abort(); }
    sa.sa_sigaction = user_trap_host_trap_entry;
    if (sigaction(SIGTRAP, &sa, &previous_trap)) { perror("user_trap_host: sigaction"); abort(); }
    if (previous_trap.sa_sigaction == user_trap_host_trap_entry) memset(&previous_trap, 0, sizeof(previous_trap));
}
/* The test's SIGTRAP handler for native breakpoints (chained). */
void user_trap_host_chain_trap(void (*fn)(int, siginfo_t *, void *))
{
    memset(&previous_trap, 0, sizeof(previous_trap));
    previous_trap.sa_sigaction = fn;
    previous_trap.sa_flags = SA_SIGINFO;
}
void user_trap_host_remove(void)
{
    resolver = NULL;
    signal(SIGSEGV, SIG_DFL);
    signal(SIGTRAP, SIG_DFL);
}
