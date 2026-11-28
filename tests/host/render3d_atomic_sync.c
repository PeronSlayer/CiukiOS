/* fx-hlpanic: production core/sync.c for render3d_atomic_test.c, with the
 * fixture's interrupt flag (host_eflags, IF = 0x200) as its cpu.h boundary,
 * so thread_context() and every kmutex/kwait check run unchanged. The
 * scheduler is the fixture's: nothing here blocks (render3d_atomic_test.c
 * runs the display worker synchronously), so schedule() is a failure.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <ciuki/kernel.h>
#include <ciuki/task.h>
#include <ciuki/work.h>
#define CIUKI_CPU_H
extern uint32_t host_eflags;
static uint32_t read_eflags(void) { return host_eflags; }
static uint32_t irq_save(void) { uint32_t f = host_eflags; host_eflags = 0; return f; }
static void irq_restore(uint32_t f) { host_eflags = f; }
#include "../../src/kernel/core/sync.c"

volatile uint64_t g_ticks;
volatile bool g_need_resched;
uint64_t g_tsc_per_ms;
bool g_cpu_tsc;
struct ciuki_boot_info g_boot;

void klog(const char *fmt, ...) { (void)fmt; }
/* The kernel's panic text, then a failed run: the fixture's verdict. */
__attribute__((noreturn)) void panic(const char *fmt, ...)
{
    char text[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    fprintf(stderr, "PANIC: %s (task=%s IF=%u)\n", text, g_current ? g_current->name : "boot",
            (host_eflags & 0x200) ? 1u : 0u);
    exit(3);
}
void schedule(void)
{
    fprintf(stderr, "unexpected block: task=%s\n", g_current ? g_current->name : "boot");
    exit(4);
}
void task_start(struct task *t) { if (t->state == T_BLOCKED) t->state = T_READY; }
void task_io_completed(struct task *t) { (void)t; }
void task_set_inherited(struct task *t, unsigned priority) { (void)t; (void)priority; }
void task_set_share_lent(struct task *t, bool lent) { (void)t; (void)lent; }
bool kwork_queue(kwork_fn fn, void *arg) { (void)fn; (void)arg; return true; }
/* fx-irqchain: the timer service is a latch (work.h); not run here, as its ring entry was not. */
void kwork_latch_raise(struct kwork_latch *latch) { (void)latch; }
