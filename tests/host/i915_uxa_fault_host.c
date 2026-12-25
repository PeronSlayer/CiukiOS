/* fx-intelops round 4: the host half of i915_uxa_owner_test.c's #PF
 * vector. A separate unit: the host's <signal.h> enumerators share names
 * with the kernel ABI's macros (BUS_ADRALN, SEGV_ACCERR), so the kernel
 * headers never meet it. SIGSEGV hands the faulting address, EIP and the
 * hardware error code (P and W: the host's U bit is the fixture's, not the
 * modelled CPL) to the kernel half; IRET resumes the access or, when the
 * kernel names a fixup, continues there. SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE 1
#include <signal.h>
#include <stdint.h>
#include <string.h>
#include <ucontext.h>
#include <unistd.h>

/* i915_uxa_owner_test.c: 1 when the kernel's handler took the fault, with
 * *resume the EIP to continue at (unchanged: retry the access). */
int uxa_host_page_fault(uint32_t cr2, uint32_t eip, uint32_t err, uint32_t *resume);

static int kernel_fault(siginfo_t *info, void *context)
{
    ucontext_t *uc = context;
    uint32_t eip = (uint32_t)uc->uc_mcontext.gregs[REG_EIP], resume = eip;
    if (!uxa_host_page_fault((uint32_t)(uintptr_t)info->si_addr, eip,
                             (uint32_t)uc->uc_mcontext.gregs[REG_ERR] & 3u, &resume)) return 0;
    if (resume != eip) uc->uc_mcontext.gregs[REG_EIP] = (greg_t)resume;
    return 1;
}
static void page_fault(int sig, siginfo_t *info, void *context)
{
    (void)sig;
    if (!kernel_fault(info, context)) {
        static const char why[] = "uxa owner: SIGSEGV outside a native alias\n";
        (void)!write(2, why, sizeof(why) - 1);
        signal(SIGSEGV, SIG_DFL);              /* the access faults again and dies */
    }
}
/* A harness that also maps a render client's GTT pages
 * (tests/host/i915_aperture_host.c, installed after this handler) hands
 * the faults outside the client's mappings here: the kernel's #PF vector
 * then decides, as above. */
int aph_foreign_fault(int sig, siginfo_t *info, void *context);
int aph_foreign_fault(int sig, siginfo_t *info, void *context) { (void)sig; return kernel_fault(info, context); }
int uxa_host_fault_install(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = page_fault;
    sa.sa_flags = SA_SIGINFO;
    sigemptyset(&sa.sa_mask);
    return sigaction(SIGSEGV, &sa, NULL);
}
