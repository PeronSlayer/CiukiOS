/* fx-exitcost: count the 4 KiB pages of one object a code path touches
 * (every page protected; the first access to each faults, is counted and
 * the page reopened), and the user-mode instructions a path retires (the
 * host PMU through perf_event_open; unavailable: -1). Host libc only: the
 * kernel headers redefine the POSIX names. SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <linux/perf_event.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>
static uint8_t *base;
static size_t pages;
static unsigned count;
static struct sigaction previous;
static void fault(int sig, siginfo_t *info, void *context)
{
    (void)context;
    uintptr_t at = (uintptr_t)info->si_addr, first = (uintptr_t)base;
    if (at < first || at >= first + pages * 4096) { sigaction(sig, &previous, 0); return; }
    count++;
    if (mprotect(base + (at - first) / 4096 * 4096, 4096, PROT_READ | PROT_WRITE)) abort();
}
void touch_arm(void *object, size_t bytes)
{
    struct sigaction action = {0};
    action.sa_sigaction = fault; action.sa_flags = SA_SIGINFO;
    sigemptyset(&action.sa_mask);
    if ((uintptr_t)object & 4095 || sigaction(SIGSEGV, &action, &previous)) abort();
    base = object; pages = (bytes + 4095) / 4096; count = 0;
    if (mprotect(base, pages * 4096, PROT_NONE)) abort();
}
unsigned touch_disarm(void)
{
    if (mprotect(base, pages * 4096, PROT_READ | PROT_WRITE) || sigaction(SIGSEGV, &previous, 0)) abort();
    return count;
}
static int insn_fd = -2;
/* Instructions retired in user mode since the first call (-1: no PMU). */
long long insn_count(void)
{
    if (insn_fd == -2) {
        struct perf_event_attr attr;
        memset(&attr, 0, sizeof(attr));
        attr.size = sizeof(attr); attr.type = PERF_TYPE_HARDWARE;
        attr.config = PERF_COUNT_HW_INSTRUCTIONS;
        attr.exclude_kernel = 1; attr.exclude_hv = 1;
        insn_fd = (int)syscall(SYS_perf_event_open, &attr, 0, -1, -1, 0);
    }
    long long value;
    if (insn_fd < 0 || read(insn_fd, &value, sizeof(value)) != sizeof(value)) return -1;
    return value;
}
