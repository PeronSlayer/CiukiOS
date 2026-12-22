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
 *  - Part 14 (review r2 finding 2): residency under the board's lock. The
 *    kernel's transfers do not page in under a preemption hold
 *    (proc/uaddr.c resolve_page: -EBUSY for a page never touched or paged
 *    out, and for a store to a copy-on-write page), while the host's
 *    process_vm_* fault every page in. user_trap_host_evict marks pages
 *    "not resident" (both directions refused) or "copy-on-write" (stores
 *    refused, the page reads as resident); ua_user_read_at/_write_at check
 *    the whole range's permissions first, then each page in ascending
 *    order, as transfer_plain does, and name the first byte that failed.
 *    The SIGSEGV handler resolves the page the executor reports
 *    (user_trap_result.resolve) as arch/trap.c does with ua_fault (a marked
 *    page becomes resident; an accessible page is already resolved; any
 *    other page fails) and resumes the thread, which runs the instruction
 *    again. Part 15 (review r3): a third mark, "paged out" (a page
 *    reclaimed after use, refused both ways, resident and writable once
 *    resolved for any access); ua_user_write_ready (every page's rights and
 *    residency, nothing written); and the single step's SIGTRAP resolves
 *    the page user_trap_step_finish reports and resumes the original
 *    instruction, as arch/trap.c's #DB path does;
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
#include <fcntl.h>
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

static int vm_read(void *dst, uint32_t src, uint32_t bytes)
{
    if (!bytes) return 0;
    struct iovec local = {dst, bytes}, remote = {(void *)(uintptr_t)src, bytes};
    return process_vm_readv(getpid(), &local, 1, &remote, 1, 0) == (ssize_t)bytes ? 0 : -1;
}
static int vm_write(uint32_t dst, const void *src, uint32_t bytes)
{
    if (!bytes) return 0;
    struct iovec local = {(void *)src, bytes}, remote = {(void *)(uintptr_t)dst, bytes};
    return process_vm_writev(getpid(), &local, 1, &remote, 1, 0) == (ssize_t)bytes ? 0 : -1;
}
/* Part 13: the kernel's extent permission check, here the process's own
 * page permissions: readable when process_vm_readv reads the range,
 * writable when process_vm_writev writes the bytes it read back unchanged
 * (the test processes are single-threaded while the executor runs). */
bool ua_range(const struct uaddr *u, uint32_t address, uint32_t bytes, uint32_t prot)
{
    (void)u;
    uint8_t chunk[256];
    for (uint32_t done = 0; done < bytes;) {
        uint32_t n = bytes - done > sizeof(chunk) ? (uint32_t)sizeof(chunk) : bytes - done;
        if (vm_read(chunk, address + done, n)) return false;
        if ((prot & 2u) && vm_write(address + done, chunk, n)) return false;
        done += n;
    }
    return true;
}
/* Part 14: pages not resident under the board's lock (1: not present,
 * 2: copy-on-write; Part 15: 3, paged out) */
static struct { uint32_t page; unsigned kind; } evicted[32];
static unsigned evicted_count;
static unsigned residency(uint32_t page)
{
    for (unsigned i = 0; i < evicted_count; i++) if (evicted[i].page == page) return evicted[i].kind;
    return 0;
}
static void mark(uint32_t address, uint32_t bytes, unsigned kind)
{
    for (uint32_t page = address & ~4095u; bytes && page <= address + bytes - 1u; page += 4096u) {
        unsigned i = 0;
        while (i < evicted_count && evicted[i].page != page) i++;
        if (i == evicted_count) {
            if (evicted_count == sizeof(evicted) / sizeof(*evicted)) abort();
            evicted_count++;
        }
        evicted[i].page = page;
        evicted[i].kind = kind;
        if (page + 4096u < page) break;
    }
}
void user_trap_host_evict(uint32_t address, uint32_t bytes, bool cow) { mark(address, bytes, cow ? 2u : 1u); }
void user_trap_host_page_out(uint32_t address, uint32_t bytes) { mark(address, bytes, 3u); }
void user_trap_host_evict_clear(void) { evicted_count = 0; }
static void resident(uint32_t page)
{
    for (unsigned i = 0; i < evicted_count; i++)
        if (evicted[i].page == page) { evicted[i] = evicted[--evicted_count]; return; }
}
/* proc/uaddr.c transfer_plain under a hold: the whole range's rights, then
 * each page's residency in order; *at the first byte that failed */
/* proc/uaddr.c checks the whole range against the extents before it
 * copies, and that check pages nothing in (a page never touched stays not
 * present, so its fault code keeps P clear). ua_range above reads the
 * range, which would page a read-only page in: the transfer's own check
 * reads the process's mappings instead (raw reads into a static buffer:
 * this runs in the SIGSEGV handler). `*at`: the first byte not allowed. */
static bool mapped(uint32_t va, uint32_t bytes, bool write, uint32_t *at)
{
    static char maps[1u << 18];
    size_t have = 0;
    int fd = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
    if (fd < 0) abort();
    for (ssize_t got; (got = read(fd, maps + have, sizeof(maps) - 1u - have)) > 0;) have += (size_t)got;
    close(fd);
    if (have >= sizeof(maps) - 1u) abort();
    maps[have] = 0;
    uint64_t p = va, end = (uint64_t)va + bytes;
    while (p < end) {
        bool found = false;
        for (const char *line = maps; *line;) {
            char *next;
            uint64_t lo = strtoull(line, &next, 16), hi = strtoull(next + 1, &next, 16);
            const char *perm = next + 1;
            if (lo <= p && p < hi && perm[0] == 'r' && (!write || perm[1] == 'w')) { p = hi; found = true; break; }
            line = strchr(line, '\n');
            if (!line) break;
            line++;
        }
        if (!found) { *at = (uint32_t)p; return false; }
    }
    return true;
}
/* every page's rights, then its residency, nothing moved (Part 15:
 * proc/uaddr.c ua_user_write_ready for a store) */
static int ready(uint32_t va, uint32_t bytes, bool write, uint32_t *at)
{
    uint32_t first = va;
    if (at) *at = va;
    if (!bytes) return 0;
    if (!mapped(va, bytes, write, &first)) {
        if (at) *at = first;
        return -1;
    }
    for (uint32_t p = va; p - va < bytes; p = (p | 4095u) + 1u) {
        unsigned kind = residency(p & ~4095u);
        if (kind == 1u || kind == 3u || (kind == 2u && write)) { if (at) *at = p; return -16; }   /* -EBUSY */
        if ((p | 4095u) == 0xffffffffu) break;
    }
    return 0;
}
static int transfer(uint32_t va, void *buffer, uint32_t bytes, bool write, uint32_t *at)
{
    int e = ready(va, bytes, write, at);
    if (e || !bytes) return e;
    return write ? vm_write(va, buffer, bytes) : vm_read(buffer, va, bytes);
}
int ua_user_write_ready(const struct uaddr *u, uint32_t va, uint32_t bytes, uint32_t *at)
{
    (void)u;
    return ready(va, bytes, true, at);
}
int ua_user_read_at(const struct uaddr *u, void *dst, uint32_t src, uint32_t bytes, uint32_t *at)
{
    (void)u;
    return transfer(src, dst, bytes, false, at);
}
int ua_user_write_at(const struct uaddr *u, uint32_t dst, const void *src, uint32_t bytes, uint32_t *at)
{
    (void)u;
    return transfer(dst, (void *)src, bytes, true, at);
}
int ua_user_read(const struct uaddr *u, void *dst, uint32_t src, uint32_t bytes)
{
    return ua_user_read_at(u, dst, src, bytes, NULL);
}
int ua_user_write(const struct uaddr *u, uint32_t dst, const void *src, uint32_t bytes)
{
    return ua_user_write_at(u, dst, src, bytes, NULL);
}
/* Part 13: a resident page's bytes (the kernel reads only frames already
 * paged in; here mincore's residency and the Part 14 model, then the
 * process's permissions). */
int ua_user_read_resident(const struct uaddr *u, void *dst, uint32_t src, uint32_t bytes)
{
    (void)u;
    if (bytes > 256u) return -1;
    for (uint32_t page = src & ~4095u; bytes && page <= src + bytes - 1u; page += 4096u) {
        unsigned char in = 0;
        if (mincore((void *)(uintptr_t)page, 4096, &in) || !(in & 1u) || residency(page) == 1u || residency(page) == 3u)
            return -1;
        if (page + 4096u < page) break;
    }
    return vm_read(dst, src, bytes);
}
/* arch/trap.c's ua_fault for the page the executor reports, as
 * proc/uaddr.c resolve_page does for anonymous memory: a load of a page
 * not present maps the shared zero frame (copy-on-write: a later store
 * still needs its own frame), a store makes the page private and
 * resident, a paged-out page comes back private and writable for either;
 * a page the access may already make is resolved (the kernel's fault
 * returns 0 for it); anything else fails (-EFAULT). */
static int resolve_page(uint32_t address, uint32_t err)
{
    uint32_t page = address & ~4095u;
    unsigned kind = residency(page);
    if (kind == 1u && !(err & 2u)) user_trap_host_evict(page, 1u, true);
    else if (kind == 3u || (kind && (err & 2u))) resident(page);
    else if (!kind) return ua_range(NULL, address, 1u, (err & 2u) ? 3u : 1u) ? 0 : -14;
    return 0;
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
/* Part 15: CR4.OSFXSR as reported to a direct executor call (0: clear,
 * FXSAVE stores only the x87/MMX part, SDM Vol. 2A FXSAVE Table 3-53) */
int user_trap_host_osfxsr = 1;
unsigned arch_user_simd(void)
{
    unsigned osxsave = 0;
    if (user_trap_host_osxsave >= 0) osxsave = (unsigned)user_trap_host_osxsave;
    else { unsigned a, b, c, d; __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1), "c"(0));
           osxsave = (c >> 27) & 1u; }
    return (cur_fx ? (user_trap_host_osfxsr ? 3u : 2u) : 0u) | (osxsave ? 4u : 0u);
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
    if (vm_read(&user_trap_host_stats.fault_stack, (uint32_t)g[REG_ESP], 4))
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

/* Part 14: arch/trap.c resolves the page the instruction needs after the
 * board's lock, and resumes the thread from the frame (string elements
 * already retired stay retired); the processor runs the instruction again.
 * Part 15: the same for a page the single step's completion reported (tf
 * is then the original instruction, the copy undone). The host's retry
 * bound only keeps a wrong address (a loop in the kernel) from running
 * forever here. true: resumed. */
static bool retried(ucontext_t *uc, greg_t *g, const struct trap_frame *tf, const struct user_trap_result *r, bool step)
{
    if (tf->vector != 14 || !r->resolve.address || resolve_page(r->resolve.address, r->resolve.err)) return false;
    bool same = r->resolve.address == user_trap_host_stats.resolved_address &&
                tf->eip == user_trap_host_stats.resolved_eip;
    user_trap_host_stats.repeats = same ? user_trap_host_stats.repeats + 1u : 0u;
    if (user_trap_host_stats.repeats >= 8u) {
        give_up("retry loop", uc, r->resolve.address, 14);
        return true;
    }
    user_trap_host_stats.resolutions++;
    user_trap_host_stats.step_resolutions += step;
    user_trap_host_stats.resolved_address = r->resolve.address;
    user_trap_host_stats.resolved_err = r->resolve.err;
    user_trap_host_stats.resolved_eip = tf->eip;
    if (!user_trap_host_stats.first_resolved) user_trap_host_stats.first_resolved = r->resolve.address;
    frame_out(g, tf);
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
    if (!done && retried(uc, g, &tf, &r, false)) return;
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
void (*user_trap_host_step_hook)(const struct trap_frame *tf);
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
    if (user_trap_host_step_hook) user_trap_host_step_hook(&tf);   /* Part 15: a reclaim before the finish */
    struct user_trap_result r;
    uint32_t cr2 = 0;
    bool done = user_trap_step_finish((const struct uaddr *)(const void *)&process_memory, &tf, pw, &r, &cr2);
    user_trap_host_stats.instructions += r.instructions;
    user_trap_host_stats.operands += r.operands;
    user_trap_host_stats.last_vector = (int)tf.vector;
    if (done) { user_trap_host_stats.completed++; frame_out(g, &tf); return; }
    if (tf.vector == 1) { user_trap_host_stats.completed++; if (deliver_debug(g, &tf, r.dr6)) return; }
    if (retried(uc, g, &tf, &r, true)) return;           /* Part 15: undone, resolved, run again */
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
