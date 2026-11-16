/* Included by cpustat.c; constant work at accounting/call boundaries, no I/O.
 * All formatting is on the once/second worker with interrupts restored.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "lease_perf.h"
#include <ciuki/process.h>
#include <ciuki/w32_core.h>
struct lease_cpu_window {
    uint32_t pid,desktop,token,generation;
    bool active,ended;
    uint64_t start,game,desktop_cpu,display;
    uint64_t calls,wall_ms,faults,barriers,barrier_us;
    uint32_t user_ms,kernel_ms;
    uint32_t reads,writes,seeks,flushes,action,flags;
    char leaf[48];
};
static struct lease_cpu_window lease_cpu;
static void lease_perf_sample(const struct task *t,bool user)
{
    if (!lease_cpu.active || !t || !t->process || t->process->pid!=lease_cpu.pid) return;
    if (user) lease_cpu.user_ms++; else lease_cpu.kernel_ms++;
}
static void lease_perf_charge(const struct task *t,uint64_t cycles)
{
    if (!lease_cpu.active || !t) return;
    uint32_t pid=t->process ? t->process->pid : 0;
    if (pid==lease_cpu.pid) lease_cpu.game+=cycles;
    else if (pid==lease_cpu.desktop) lease_cpu.desktop_cpu+=cycles;
    else if (!t->process && !strncmp(t->name,"display-",8)) lease_cpu.display+=cycles;
}
void lease_perf_begin(uint32_t pid,uint32_t desktop,uint32_t token,uint32_t generation)
{
    uint32_t f=irq_save();
    cpu_account();
    lease_cpu=(struct lease_cpu_window){.pid=pid,.desktop=desktop,.token=token,
        .generation=generation,.active=true,.start=g_ticks};
    irq_restore(f);
}
void lease_perf_end(uint32_t token)
{
    uint32_t f=irq_save();
    if (lease_cpu.active && lease_cpu.token==token) {
        cpu_account(); lease_cpu.active=false; lease_cpu.ended=true;
    }
    irq_restore(f);
}
void lease_perf_syscall(uint32_t pid,uint64_t elapsed)
{
    uint32_t f=irq_save();
    if (lease_cpu.active && lease_cpu.pid==pid) { lease_cpu.calls++; lease_cpu.wall_ms+=elapsed; }
    irq_restore(f);
}
void lease_perf_fault(uint32_t pid)
{
    uint32_t f=irq_save();
    if (lease_cpu.active && lease_cpu.pid==pid) lease_cpu.faults++;
    irq_restore(f);
}
void lease_perf_file(uint32_t pid,uint32_t action,uint32_t barriers,uint64_t us)
{
    uint32_t f=irq_save();
    if (lease_cpu.active && lease_cpu.pid==pid) {
        lease_cpu.barriers+=barriers; lease_cpu.barrier_us+=us;
        if (action==W32_F_READ) lease_cpu.reads++;
        if (action==W32_F_WRITE) lease_cpu.writes++;
        if (action==W32_F_SEEK) lease_cpu.seeks++;
        if (action==W32_F_FLUSH) lease_cpu.flushes++;
    }
    irq_restore(f);
}
void lease_perf_path(uint32_t pid,uint32_t action,uint32_t flags,const char *leaf)
{
    uint32_t f=irq_save();
    if (lease_cpu.active && lease_cpu.pid==pid) {
        lease_cpu.action=action; lease_cpu.flags=flags;
        unsigned i=0;
        for (;leaf && leaf[i] && i<sizeof(lease_cpu.leaf)-1;i++) {
            unsigned char c=(unsigned char)leaf[i];
            lease_cpu.leaf[i]=c>32 && c<127 ? (char)c : '_';
        }
        lease_cpu.leaf[i]=0;
    }
    irq_restore(f);
}
static void lease_perf_poll(void)
{
    uint32_t f=irq_save();
    uint64_t end=g_ticks;
    if ((!lease_cpu.active && !lease_cpu.ended) ||
        (lease_cpu.active && end-lease_cpu.start<1000)) { irq_restore(f); return; }
    cpu_account();
    struct lease_cpu_window w=lease_cpu;
    lease_cpu=(struct lease_cpu_window){.pid=w.pid,.desktop=w.desktop,.token=w.token,
        .generation=w.generation,.active=w.active,.start=end};
    irq_restore(f);
    klog_periodic("[3d] cpu pid=%u token=%u generation=%u start_ms=%llu end_ms=%llu game_us=%llu desktop_us=%llu display_us=%llu ended=%u",
        w.pid,w.token,w.generation,w.start,end,w.game*1000/per_ms(),
        w.desktop_cpu*1000/per_ms(),w.display*1000/per_ms(),w.ended);
    klog_periodic("[3d] calls pid=%u syscalls=%llu wall_ms=%llu user_ms=%u kernel_ms=%u faults=%llu barriers=%llu barrier_us=%llu reads=%u writes=%u seeks=%u flushes=%u",
        w.pid,w.calls,w.wall_ms,w.user_ms,w.kernel_ms,w.faults,w.barriers,w.barrier_us,w.reads,w.writes,w.seeks,w.flushes);
    if (w.leaf[0]) klog_periodic("[3d] io pid=%u action=%u flags=%08x last_leaf=%s",w.pid,w.action,w.flags,w.leaf);
}
