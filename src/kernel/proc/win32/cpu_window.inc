/* Included by objects.c. Accounting starts at process creation, independent
 * of a display lease or of any individual thread's activity window.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/cpustat.h>
#include <ciuki/w32_core.h>
#include "latency.h"
extern uint64_t g_tsc_per_ms __attribute__((weak));

static uint64_t w32_cpu_delta(uint64_t start)
{
    uint64_t end = cpu_path_clock ? cpu_path_clock() : 0;
    return end > start ? end - start : 0;
}
static void w32_cpu_add(struct w32_cpu_window *w, enum w32_cpu_class key, uint64_t cycles)
{
    w->active = true;
    w->fixed[key].count++;
    w->fixed[key].cycles += cycles;
}
void w32_cpu_event(struct proc_thread *t, enum w32_cpu_class key, uint64_t start)
{
    if (!t || !t->process->w32) return;
    uint64_t cycles = w32_cpu_delta(start);
    uint32_t f = irq_save();
    w32_cpu_add(&t->process->w32->cpu, key, cycles);
    irq_restore(f);
}
void w32_cpu_trap(struct proc_thread *t, uint32_t vector, uint64_t start)
{
    switch (vector) {
    case 1: w32_cpu_event(t, W32_CPU_DB, start); break;
    case 3: w32_cpu_event(t, W32_CPU_BP, start); break;
    case 6: w32_cpu_event(t, W32_CPU_UD, start); break;
    case 13: w32_cpu_event(t, W32_CPU_GP, start); break;
    case 14: w32_cpu_event(t, W32_CPU_PF, start); break;
    }
}

/* Read syscall_cpu before the lease profiler marks the end of the body.
 * The resident Diagnostic path also comes here. Never format or allocate
 * on the caller, which may own the loader lock. */
#define CPU_NATIVE_KEY 0xffffu
void w32_cpu_call(struct proc_thread *t, uint32_t op, uint32_t action)
{
    if (!t || !t->process->w32) return;
    struct w32_cpu_window *w = &t->process->w32->cpu;
    uint64_t cycles = w32_cpu_delta(t->task->syscall_cpu);
    uint32_t f = irq_save();
    if (op == W32_CONTEXT && (action == W32_CTX_GET || action == W32_CTX_SET)) {
        bool get = action == W32_CTX_GET;
        w32_cpu_add(w, get ? W32_CPU_GET : W32_CPU_SET, cycles);
        /* Fourth payload word of the validated context record is flags. */
        if (t->task->w32_call_words[3] & 0x10)
            w32_cpu_add(w, get ? W32_CPU_GET_DR : W32_CPU_SET_DR, cycles);
    } else if (op == W32_VM_PROTECT || op == W32_VM_QUERY) {
        w32_cpu_add(w, op == W32_VM_PROTECT ? W32_CPU_PROTECT : W32_CPU_QUERY, cycles);
    } else {
        if (op == W32_NATIVE_DIAGNOSTIC) op = CPU_NATIVE_KEY;
        unsigned i = 0;
        while (i < w->used && (w->calls[i].op != op || w->calls[i].action != action)) i++;
        if (i == ARRAY_SIZE(w->calls) || op > UINT16_MAX || action > UINT16_MAX)
            w32_cpu_add(w, W32_CPU_OTHER, cycles);
        else {
            struct w32_cpu_call_cost *c = &w->calls[i];
            if (i == w->used) {
                w->used++;
                c->op = op;
                c->action = action;
            }
            w->active = true;
            c->count++;
            c->cycles += cycles;
        }
    }
    irq_restore(f);
}

static uint64_t w32_cpu_per_ms(void)
{
    return &g_tsc_per_ms && g_tsc_per_ms ? g_tsc_per_ms : 1;
}

/* Filter only the private snapshot. The reporting threshold includes
 * overlapping categories such as SEH inside a trap. */
static bool w32_cpu_reportable(const struct w32_cpu_window *w)
{
    uint64_t cycles = 0;
    for (unsigned i = 0; i < W32_CPU_CLASSES; i++) {
        if (i <= W32_CPU_SEH && w->fixed[i].count >= 1000) return true;
        cycles += w->fixed[i].cycles;
    }
    for (unsigned i = 0; i < w->used; i++) cycles += w->calls[i].cycles;
    return cycles >= 50 * w32_cpu_per_ms();
}

/* Sparse batches keep the serial load small. An omitted class has zero
 * completions. A snapshot is private before the first potentially sleeping
 * log call. No pointer into a process survives that call. */
static void w32_cpu_print(uint32_t pid, uint32_t end, const struct w32_cpu_window *w)
{
    static const char *const names[W32_CPU_CLASSES] = {
        "DB","BP","UD","GP","PF","SEH","ReadDR","WriteDR","GetDR","SetDR",
        "GetThreadContext","SetThreadContext","VirtualProtect","VirtualQuery","Other"
    };
    uint64_t scale = w32_cpu_per_ms();
    extern void w32_log_nowait(const char *,...) __attribute__((weak));
    void (*emit)(const char *,...) = w32_log_nowait ? w32_log_nowait : klog;
    struct entry {
        const char *name;
        uint32_t op, action, count;
        unsigned long long us;
    } first = {0};
    for (unsigned i = 0; i < W32_CPU_CLASSES + w->used; i++) {
        const char *name;
        uint32_t count, action = 0, op = 0;
        uint64_t cycles;
        if (i < W32_CPU_CLASSES) {
            if (!w->fixed[i].count) continue;
            name = names[i];
            count = w->fixed[i].count;
            cycles = w->fixed[i].cycles;
        } else {
            const struct w32_cpu_call_cost *c = &w->calls[i-W32_CPU_CLASSES];
            op = c->op == CPU_NATIVE_KEY ? W32_NATIVE_DIAGNOSTIC : c->op;
            action = c->action;
            name = w32_call_name(op, action);
            count = c->count;
            cycles = c->cycles;
        }
        unsigned long long us = cycles * 1000 / scale;
        /* Keep typed fields for the log collector. Two worst-case entries
         * including full-width decimal values fit in a 240-byte record. */
        if (!first.name) first = (struct entry){name,op,action,count,us};
        else {
            emit("[win32] cpu-window pid=%u start_ms=%u end_ms=%u call=%s.%u.%u count=%u us=%llu call=%s.%u.%u count=%u us=%llu",
                 pid,w->start,end,first.name,first.op,first.action,first.count,first.us,name,op,action,count,us);
            first.name = NULL;
        }
    }
    if (first.name)
        emit("[win32] cpu-window pid=%u start_ms=%u end_ms=%u call=%s.%u.%u count=%u us=%llu",
             pid,w->start,end,first.name,first.op,first.action,first.count,first.us);
}
static bool w32_cpu_drain(struct w32_process *s, uint32_t cut)
{
    bool exiting = s != NULL;
    uint32_t f = irq_save();
    if (!s) {
        s = w32_processes;
        while (s && (int32_t)(cut - s->cpu.start) <= 0) s = s->next;
        if (!s) { irq_restore(f); return false; }
    }
    struct w32_cpu_window w = s->cpu;
    uint32_t end = (uint32_t)g_ticks, pid = s->owner->pid;
    memset(&s->cpu,0,sizeof(s->cpu));
    s->cpu.start = end;
    irq_restore(f);
    if (w.active && (exiting || w32_cpu_reportable(&w))) w32_cpu_print(pid,end,&w);
    return true;
}
void w32_cpu_poll(void)
{
    uint32_t cut = (uint32_t)g_ticks;
    while (w32_cpu_drain(NULL, cut)) {}
}
