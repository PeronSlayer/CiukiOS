/* Included by cpustat.c; constant work at accounting/call boundaries, no I/O.
 * All formatting is on the once/second worker with interrupts restored.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "lease_perf.h"
#include <ciuki/cpustat.h>   /* fx-hlperf2: cpu_call_end */
#include <ciuki/process.h>
#include <ciuki/w32_core.h>
struct lease_cpu_window {
    uint32_t pid,desktop,token,generation;
    bool active,ended;
    uint64_t start,game,desktop_cpu,display;
    uint64_t calls,wall_ms,faults,barriers,barrier_us;
    uint32_t user_ms,kernel_ms;
    uint32_t crt_base;
    bool crt_checked, crt_failed, crt_reported;
    uint32_t reads,writes,seeks,flushes,action,flags;
    char leaf[48];
};
static struct lease_cpu_window lease_cpu;
/* fx-q3cpu round 2: the DRM control steps (core/render3d_transport.c). */
extern void w32_render3d_submit_report(uint32_t) __attribute__((weak));
/* fx-q3mesa: where the lease's CPU goes, read once a second on the T23.
 * IRQ0 samples the interrupted EIP of the game's threads into 4 KiB pages
 * (space-saving top table: a newcomer replaces the least-sampled page and
 * inherits its count, as cost_sample does), the ticks of each game, desktop
 * and display-worker task, and each Win32 operation the game issues.
 * Fixed tables, bounded scans, no allocation, no I/O in the IRQ. */
#define LEASE_PROF_SLOTS 64u
#define LEASE_PROF_PRINT 10u
#define LEASE_TASK_SLOTS 8u
#define LEASE_TASK_PRINT 6u
#define LEASE_OP_SLOTS 16u
#define LEASE_OP_PRINT 10u
/* fx-hlperf2: the same operations by the CPU their calls ran (cycles of the
 * calling thread from its int 0x80 entry to the call's end, cpu_call_end:
 * no interrupt, no blocked time), so a trial attributes the kernel time per
 * operation. Boot 197 (Half-Life, T23) showed kernel_ms 400-566 per window
 * and 4000-8500 calls with no time per call: "[3d] ops" counts wall
 * milliseconds, 0 for any call under 1 ms. A separate table, weighted by
 * cycles: an operation present is updated; a newcomer takes an empty slot,
 * else replaces the slot of fewest cycles, whose cycles go to other_us (the
 * printed entries are exact since they entered). 16 slots, the 10 largest
 * printed once a second as "[3d] ops-cpu pid=P calls=N cpu_us=T tail_us=X
 * tail_max_us=Y other_us=O top=op.action:count/us/max_us,..." (cpu_us: every
 * call of the window; tail_us: the calls' remainders after the body, mostly
 * the IF-clear exit with schedule(), whose timer ticks the sampler can only
 * credit to the user return address, the ntdll int 0x80 return of boot 197). */
#define LEASE_CPU_SLOTS 16u
#define LEASE_CPU_PRINT 10u
/* klog_periodic keeps 254 bytes a record (output.c log_line): the head (about
 * 100 bytes) and at most 139 bytes of entries; the entries that do not fit
 * follow in one "[3d] ops-cpu pid=P more=..." record. */
#define LEASE_CPU_LIST 140u
/* fx-q3cpu round 2 (lead decision 2026-11-21 item 3): the same samples in
 * 64-byte buckets, so a hardware run names the hot functions of a page (the
 * trial's 4 KiB top pages mixed the heap, user32's copy loops and display
 * code). 128 slots, the same space-saving replacement; printed once a second
 * as "[3d] prof64 pid=P replaced=R top=ADDR:COUNT,..." (12 largest). */
#define LEASE_LINE_SLOTS 128u
#define LEASE_LINE_PRINT 12u
#define LEASE_USER_PROFILE 1
#define LEASE_USER_SLOTS 128u
#define LEASE_USER_PRINT 8u
#define LEASE_CRT_SLOTS 128u
struct lease_crt_entry { uint32_t address,count,move,copy,compare; };
extern bool w32_profile_resolve(uint32_t,uint32_t,char [64],uint32_t *) __attribute__((weak));
/* fx-q3cpu3: the same samples by 1 MiB region of the address space, exact:
 * one 16-bit counter per region (4096 of them, 8 KiB, no replacement), one
 * increment a sample. The two top lists name the hottest pages and lines
 * and replace the others (boot 131: about 300 and 360 samples a second
 * replaced, of about 830), so most of a second had no address at all. A
 * region is a module or a part of one: the [win32] module records give
 * each DLL's base, the kernel image and its loadable modules have regions
 * of their own. Printed once a second as "[3d] prof-regions pid=P
 * samples=S exe=E dll=D gate=G kernel=K rest=R top=RRR:COUNT,..." (the 16
 * largest; RRR is the address >> 20 in hex; exe: below 10000000, dll: up
 * to 7fdfffff, gate: the shared page and system-call gate at 7ffe0000,
 * kernel: the rest; rest: samples of the regions not printed). */
#define LEASE_REGION_SLOTS 4096u
#define LEASE_REGION_PRINT 16u
struct lease_prof_window {
    uint16_t regions[LEASE_REGION_SLOTS];
    struct { uint32_t page,count; } pages[LEASE_PROF_SLOTS];
    struct { uint32_t line,count; } lines[LEASE_LINE_SLOTS];
    uint32_t lines_replaced;
    struct { uint32_t tid,address,count; } users[LEASE_USER_SLOTS];
    uint32_t user_dropped;
    struct lease_crt_entry callers[LEASE_CRT_SLOTS];
    uint32_t crt_hits,crt_missed;
    struct { uint32_t id,user,kernel; char name[9]; char group; } tasks[LEASE_TASK_SLOTS];
    struct { uint32_t key,count,ms; } ops[LEASE_OP_SLOTS];
    uint32_t samples,user,kernel,replaced,tasks_other,ops_other;
    struct { uint32_t key,count; uint64_t cycles,max; } cpu[LEASE_CPU_SLOTS]; /* fx-hlperf2 */
    uint64_t cpu_cycles,cpu_other,cpu_tail,cpu_tail_max;
    uint32_t cpu_calls;
    /* fx-hlplay round 2: the game's W32_VM_ALLOC/W32_VM_FREE by class.
     * runtime: MEM_RESERVE|MEM_COMMIT|MEM_TOP_DOWN at no address, the Win32
     * runtime's page allocator (services map: gdi32, kernel32 temporaries,
     * heap segments and large blocks); commit: MEM_COMMIT alone into a
     * reservation (a C runtime's own heap, e.g. the MSVC 6 small-block heap
     * on Windows 9x); reserve: MEM_RESERVE alone; app: any other reserve and
     * commit (the program's VirtualAlloc). upd12a showed 100-550 allocations
     * a second with no way to tell their caller. */
    struct { uint32_t runtime,commit,reserve,app,release,decommit,failed,page,small,large,kib; } vm;
};
static struct lease_prof_window lease_prof;
/* fx-hlfps item 4: every 10 s, the hottest code of the busiest thread, by
 * name. The once-a-second user buckets (tid, 64-byte address) are merged
 * here by the worker into a 10-second table (the same bounded replacement:
 * 128 entries, replaced samples counted, never inherited). At the end of a
 * window the worker takes the thread with the most samples and its 8
 * largest buckets. Naming a bucket reads the module's .csym table
 * (proc/win32/csym.h), which only the process's own context may do: the next
 * Win32 system call of that process names them (lease_perf_syscall, at most
 * 8 bounded binary searches), and the worker prints them at its next turn as
 * "[prof-hot]" records: a header and one record per bucket with its module,
 * RVA and function+offset (the modules CiukiOS builds carry a table; the
 * program's own code is named by module and RVA; of the program's memory only
 * a module's headers and .csym table are read, diagnostics.c). A process that
 * makes no system call for 2 s, or a lease that ends, gets the records with
 * module and RVA alone. At most 9 records a window. */
#define LEASE_HOT_MS 10000u
#define LEASE_HOT_WAIT_MS 2000u
#define LEASE_HOT_SLOTS 128u
#define LEASE_HOT_THREADS 16u
#define LEASE_HOT_PRINT 8u
enum { LEASE_HOT_IDLE, LEASE_HOT_PENDING, LEASE_HOT_RESOLVING, LEASE_HOT_READY };
extern bool w32_profile_symbol(uint32_t,uint32_t,char [64],uint32_t *,char [48],uint32_t *) __attribute__((weak));
struct lease_hot_entry {
    uint32_t address,count,base,offset;
    bool mapped;
    char module[64],function[48];
};
static struct {
    /* The window being counted (the worker's alone). */
    uint32_t pid;
    uint64_t start;
    struct { uint32_t tid,address,count; } buckets[LEASE_HOT_SLOTS];
    struct { uint32_t tid,count; } threads[LEASE_HOT_THREADS];
    uint32_t samples,user,replaced,threads_other;
    /* The request: written by the worker in IDLE, named by the process in
     * RESOLVING, printed by the worker in READY (changes under irq_save). */
    volatile uint32_t state;
    uint32_t asked_pid,tid,thread_samples,window_samples,window_user,window_ms,window_replaced,n;
    uint64_t asked;
    struct lease_hot_entry top[LEASE_HOT_PRINT];
} lease_hot;
static void lease_prof_page(uint32_t eip)
{
    uint32_t page=eip&~0xFFFu;
    unsigned low=0;
    for (unsigned i=0;i<LEASE_PROF_SLOTS;i++) {
        if (lease_prof.pages[i].count && lease_prof.pages[i].page==page) { lease_prof.pages[i].count++; return; }
        if (lease_prof.pages[i].count<lease_prof.pages[low].count) low=i;
    }
    if (lease_prof.pages[low].count) lease_prof.replaced++;
    lease_prof.pages[low].page=page;
    lease_prof.pages[low].count++;
}
static void lease_prof_line(uint32_t eip)
{
    uint32_t line=eip&~0x3Fu;
    unsigned low=0;
    for (unsigned i=0;i<LEASE_LINE_SLOTS;i++) {
        if (lease_prof.lines[i].count && lease_prof.lines[i].line==line) { lease_prof.lines[i].count++; return; }
        if (lease_prof.lines[i].count<lease_prof.lines[low].count) low=i;
    }
    if (lease_prof.lines[low].count) lease_prof.lines_replaced++;
    lease_prof.lines[low].line=line;
    lease_prof.lines[low].count++;
}
/* IRQ0 captures a stable identity and EIP, never reads a loader list,
 * faults user memory, allocates, waits or logs. Counts are exact for retained
 * entries; overflow is counted explicitly instead of inheriting old hits. */
static void lease_prof_user(const struct task *t,uint32_t eip) {
    const struct proc_thread *thread=t->proc_thread;
    if (!thread || thread->task!=t) return;
    uint32_t address=eip&~63u;
    unsigned empty=LEASE_USER_SLOTS,low=0;
    for (unsigned i=0;i<LEASE_USER_SLOTS;i++) {
        if (lease_prof.users[i].count && lease_prof.users[i].tid==thread->tid &&
            lease_prof.users[i].address==address) {lease_prof.users[i].count++;return;}
        if (!lease_prof.users[i].count && empty==LEASE_USER_SLOTS) empty=i;
        if (lease_prof.users[i].count<lease_prof.users[low].count) low=i;
    }
    if (empty==LEASE_USER_SLOTS) {
        empty=low;lease_prof.user_dropped+=lease_prof.users[low].count;
    }
    {
        lease_prof.users[empty].tid=thread->tid;
        lease_prof.users[empty].address=address;
        lease_prof.users[empty].count=1;
    }
}
static void lease_prof_task(const struct task *t,char group,bool user)
{
    unsigned slot=LEASE_TASK_SLOTS;
    for (unsigned i=0;i<LEASE_TASK_SLOTS;i++)
        if (lease_prof.tasks[i].group && lease_prof.tasks[i].id==t->id) { slot=i; break; }
    for (unsigned i=0;slot==LEASE_TASK_SLOTS && i<LEASE_TASK_SLOTS;i++)
        if (!lease_prof.tasks[i].group) {
            slot=i; lease_prof.tasks[i].id=t->id; lease_prof.tasks[i].group=group;
            unsigned n=0;
            for (;n<8 && t->name[n];n++) {
                char c=t->name[n];
                lease_prof.tasks[i].name[n]=c>32 && c<127 && c!=',' && c!=':' ? c : '_';
            }
            lease_prof.tasks[i].name[n]=0;
        }
    if (slot==LEASE_TASK_SLOTS) { lease_prof.tasks_other++; return; }
    if (user) lease_prof.tasks[slot].user++; else lease_prof.tasks[slot].kernel++;
}
static void lease_perf_sample(const struct task *t,bool user,uint32_t eip)
{
    if (!lease_cpu.active || !t) return;
    uint32_t pid=t->process ? t->process->pid : 0;
    if (pid==lease_cpu.pid) {
        if (user) {lease_cpu.user_ms++;lease_prof_user(t,eip);} else lease_cpu.kernel_ms++;
        lease_prof.samples++;
        if (user) lease_prof.user++; else lease_prof.kernel++;
        lease_prof_page(eip);
        lease_prof_line(eip);
        if (lease_prof.regions[eip>>20]!=UINT16_MAX) lease_prof.regions[eip>>20]++;
        lease_prof_task(t,'g',user);
    } else if (pid && pid==lease_cpu.desktop) lease_prof_task(t,'d',user);
    else if (!t->process && !strncmp(t->name,"display-",8)) lease_prof_task(t,'k',user);
}
/* fx-gtaperf: the pinned i386 Wine 10 memcpy thunk jumps to memmove.
 * The return address is [entry ESP]. Correct the interrupt's ESP for
 * the pushes, local frame and pops of the recognized CRT (w32_profile_crt).
 * In the body check EBP as well. At memmove+0x230 [ESP] itself is a local. */
static __attribute__((unused)) void lease_crt_sample(const struct task *t,uint32_t pc,uint32_t esp,uint32_t ebp)
{
    if (!lease_cpu.active || !lease_cpu.crt_base || !t->process || t->process->pid!=lease_cpu.pid) return;
    uint32_t rva=pc-lease_cpu.crt_base,delta=0;
    bool copy=rva>=0x4c180 && rva<0x4c18b;
    bool sse2=rva>=0x48218 && rva<=0x48406;
    bool move=sse2 || (rva>=0x4d050 && rva<=0x4d2b3);
    if (copy) {
        if (rva>=0x4c183 && rva<0x4c186) delta=4;
    } else if (sse2) {
        /* Wine 10 string.c, sse2_memmove. Both copy directions have
         * their own pop edi / pop esi / ret. The second body starts
         * just after the first ret, with both registers still saved. */
        uint32_t ret=rva<=0x482f4 ? 0x482f4 : 0x48406;
        if (rva<0x4821a) delta=4*(rva-0x48218);
        else delta=rva>=ret-2 ? 4*(ret-rva) : 8;
    } else {
        if (!move && (rva<0x4ced0 || rva>0x4d043)) return;
        uint32_t push=move ? 0x4d05d : 0x4ced2,ret=move ? 0x4d2b3 : 0x4d043;
        if (rva>push && rva<push+3) delta=4;
        else if (rva>=push+3) {
            if (rva<=push+6) delta=4*(rva-push-2);
            else if (rva>=ret-4) delta=4*(ret-rva);
            else delta=move ? 44 : 48;
            if (delta && esp+delta!=ebp+4) {lease_prof.crt_missed++;return;}
        }
    }
    uint32_t address;
    if (esp>CIUKI_MAIN_STACK_LIMIT-4u-delta || !ua_profile_word ||
        !ua_profile_word(t->process->memory,esp+delta,&address) || address<0x10000 || address>=CIUKI_MAIN_STACK_LIMIT) {
        lease_prof.crt_missed++;return;
    }
    /* No symbol lookup or user-string access in IRQ0. Only exact return
     * PCs are merged. Keep separate counts for all three routines. */
    unsigned low=0;
    for (unsigned i=0;i<LEASE_CRT_SLOTS;i++) {
        struct lease_crt_entry *e=&lease_prof.callers[i];
        if (!e->count || e->address==address) {low=i;break;}
        if (e->count<lease_prof.callers[low].count) low=i;
    }
    struct lease_crt_entry *e=&lease_prof.callers[low];
    if (e->address!=address) {
        lease_prof.crt_missed+=e->count;
        lease_prof.crt_hits-=e->count;
        *e=(struct lease_crt_entry){.address=address};
    }
    e->count++;
    if (move) e->move++; else if (copy) e->copy++; else e->compare++;
    lease_prof.crt_hits++;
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
    memset(&lease_prof,0,sizeof(lease_prof));   /* in place: the window holds the 8 KiB region table */
    lease_hot.pid=0;   /* fx-hlfps: a new 10-second window at the next merge */
    if (lease_hot.state==LEASE_HOT_PENDING) lease_hot.state=LEASE_HOT_IDLE;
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
/* fx-hlperf2: a profiled call's remainder after its body, given at its
 * return to user mode (cpustat.c cpu_user_return, IF clear): the window's
 * total and largest, for the game's threads only. */
static __attribute__((unused)) void lease_perf_tail(const struct task *t,uint64_t cycles)
{
    if (!lease_cpu.active || !t || !t->process || t->process->pid!=lease_cpu.pid) return;
    lease_prof.cpu_tail+=cycles;
    if (cycles>lease_prof.cpu_tail_max) lease_prof.cpu_tail_max=cycles;
}
static void lease_prof_cpu(uint32_t key,uint64_t cycles)
{
    lease_prof.cpu_calls++; lease_prof.cpu_cycles+=cycles;
    unsigned slot=LEASE_CPU_SLOTS,low=0;
    for (unsigned i=0;i<LEASE_CPU_SLOTS;i++) {
        if (lease_prof.cpu[i].count && lease_prof.cpu[i].key==key) { slot=i; break; }
        if (!lease_prof.cpu[i].count) { if (lease_prof.cpu[low].count) low=i; }
        else if (lease_prof.cpu[low].count && lease_prof.cpu[i].cycles<lease_prof.cpu[low].cycles) low=i;
    }
    if (slot==LEASE_CPU_SLOTS) {
        slot=low;
        lease_prof.cpu_other+=lease_prof.cpu[slot].cycles;
        lease_prof.cpu[slot].key=key; lease_prof.cpu[slot].count=0;
        lease_prof.cpu[slot].cycles=lease_prof.cpu[slot].max=0;
    }
    lease_prof.cpu[slot].count++; lease_prof.cpu[slot].cycles+=cycles;
    if (cycles>lease_prof.cpu[slot].max) lease_prof.cpu[slot].max=cycles;
}
void lease_perf_syscall(uint32_t pid,uint64_t elapsed,uint32_t operation,uint32_t action)
{
    /* fx-hlperf2: called by the calling thread at the call's end, so this is
     * the call's CPU from its int 0x80 entry (cpustat.c cpu_trap_enter). */
    uint64_t cycles=cpu_call_end ? cpu_call_end() : 0;
    uint32_t probe=0;
    uint32_t f=irq_save();
    if (lease_cpu.active && lease_cpu.pid==pid) {
        if (w32_profile_crt && !lease_cpu.crt_checked) {
            lease_cpu.crt_checked=true;
            probe=lease_cpu.token;
        }
        lease_cpu.calls++; lease_cpu.wall_ms+=elapsed;
        /* Native calls (W32_NATIVE_DIAGNOSTIC, action = call number) print as 65535.nr;
         * records refused before dispatch (W32_REFUSED_RECORD) as 65534.<operation>;
         * W32_DISPLAY with its action, e.g. 513.3 for FRAME (fx-hlfix);
         * W32_DIAGNOSTIC with its kind, e.g. 11.5 for the protection trace
         * (fx-gtamenu). */
        uint32_t key=(operation>0xFFFFu ? 0xFFFFu : operation)<<16|(action&0xFFFFu),ms=elapsed>UINT32_MAX ? UINT32_MAX : (uint32_t)elapsed;
        /* Space-saving like the pages: a newcomer takes the least-counted
         * slot and inherits its count; `other` counts the replacements. */
        unsigned slot=LEASE_OP_SLOTS,low=0;
        for (unsigned i=0;i<LEASE_OP_SLOTS && slot==LEASE_OP_SLOTS;i++) {
            if (lease_prof.ops[i].count && lease_prof.ops[i].key==key) slot=i;
            else if (lease_prof.ops[i].count<lease_prof.ops[low].count) low=i;
        }
        if (slot==LEASE_OP_SLOTS) {
            slot=low;
            if (lease_prof.ops[slot].count) lease_prof.ops_other++;
            lease_prof.ops[slot].key=key;
        }
        lease_prof.ops[slot].count++; lease_prof.ops[slot].ms+=ms;
        lease_prof_cpu(key,cycles);
    }
    irq_restore(f);
    if (probe) {
        uint32_t base=w32_profile_crt(pid);
        f=irq_save();
        if (lease_cpu.active && lease_cpu.pid==pid && lease_cpu.token==probe) {
            lease_cpu.crt_base=base;
            /* A poll can fall inside the probe. Publish failure only when
             * the probe returns, and keep retrying on later windows. */
            lease_cpu.crt_failed=!base;
        }
        irq_restore(f);
    }
    /* fx-hlfps: the hot list's names, in this process's own context. */
    if (w32_profile_symbol && lease_hot.state==LEASE_HOT_PENDING && lease_hot.asked_pid==pid) {
        f=irq_save();
        bool mine=lease_hot.state==LEASE_HOT_PENDING && lease_hot.asked_pid==pid;
        if (mine) lease_hot.state=LEASE_HOT_RESOLVING;
        irq_restore(f);
        if (mine) {
            for (unsigned k=0;k<lease_hot.n;k++) {
                struct lease_hot_entry *e=&lease_hot.top[k];
                e->mapped=w32_profile_symbol(pid,e->address,e->module,&e->base,e->function,&e->offset);
            }
            /* fx-hlfpsmerge: the names are the profiler's work, not the call's:
             * fx-hlperf2's tail ("[3d] ops-cpu" tail_us, cpustat.c
             * cpu_user_return) restarts after them. */
            if (cpu_call_end) (void)cpu_call_end();
            probe=0; /* This also covers any CRT layout check above. */
            f=irq_save();lease_hot.state=LEASE_HOT_READY;irq_restore(f);
        }
    }
    if (probe && cpu_call_end) (void)cpu_call_end();
}
void lease_perf_vm(uint32_t pid,uint32_t operation,uint32_t flags,uint32_t address,uint32_t bytes,int32_t status)
{
    uint32_t f=irq_save();
    if (lease_cpu.active && lease_cpu.pid==pid) {
        if (status) lease_prof.vm.failed++;
        else if (operation==W32_VM_FREE) {
            if (flags==W32_MEM_DECOMMIT) lease_prof.vm.decommit++; else lease_prof.vm.release++;
        } else if (operation==W32_VM_ALLOC) {
            uint32_t kind=flags&(W32_MEM_RESERVE|W32_MEM_COMMIT);
            if (kind==W32_MEM_COMMIT) lease_prof.vm.commit++;
            else if (kind==W32_MEM_RESERVE) lease_prof.vm.reserve++;
            else if (!address && flags&W32_MEM_TOP_DOWN) lease_prof.vm.runtime++;
            else lease_prof.vm.app++;
            if (bytes<=4096u) lease_prof.vm.page++; else if (bytes<=65536u) lease_prof.vm.small++; else lease_prof.vm.large++;
            lease_prof.vm.kib+=(bytes+1023u)/1024u;
        }
    }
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
/* fx-hlfps: one second's user buckets into the 10-second table (128 x 128
 * comparisons on the worker), before the second's report takes them. */
static void lease_hot_merge(uint32_t pid,const struct lease_prof_window *p,uint64_t start)
{
    if (lease_hot.pid!=pid) {
        memset(lease_hot.buckets,0,sizeof(lease_hot.buckets));
        memset(lease_hot.threads,0,sizeof(lease_hot.threads));
        lease_hot.samples=lease_hot.user=lease_hot.replaced=lease_hot.threads_other=0;
        lease_hot.pid=pid;lease_hot.start=start;
    }
    lease_hot.samples+=p->samples;lease_hot.user+=p->user;lease_hot.replaced+=p->user_dropped;
    for (unsigned i=0;i<LEASE_USER_SLOTS;i++) {
        const uint32_t count=p->users[i].count,tid=p->users[i].tid,address=p->users[i].address;
        if (!count) continue;
        unsigned t=0;
        while (t<LEASE_HOT_THREADS && lease_hot.threads[t].count && lease_hot.threads[t].tid!=tid) t++;
        if (t<LEASE_HOT_THREADS) {lease_hot.threads[t].tid=tid;lease_hot.threads[t].count+=count;}
        else lease_hot.threads_other+=count;
        unsigned slot=LEASE_HOT_SLOTS,empty=LEASE_HOT_SLOTS,low=0;
        for (unsigned j=0;j<LEASE_HOT_SLOTS && slot==LEASE_HOT_SLOTS;j++) {
            if (lease_hot.buckets[j].count && lease_hot.buckets[j].tid==tid && lease_hot.buckets[j].address==address) slot=j;
            else if (!lease_hot.buckets[j].count && empty==LEASE_HOT_SLOTS) empty=j;
            else if (lease_hot.buckets[j].count<lease_hot.buckets[low].count) low=j;
        }
        if (slot==LEASE_HOT_SLOTS) {
            if (empty<LEASE_HOT_SLOTS) slot=empty;
            else if (lease_hot.buckets[low].count<count) {
                slot=low;lease_hot.replaced+=lease_hot.buckets[low].count;
            } else {lease_hot.replaced+=count;continue;}
            lease_hot.buckets[slot].tid=tid;lease_hot.buckets[slot].address=address;lease_hot.buckets[slot].count=0;
        }
        lease_hot.buckets[slot].count+=count;
    }
}
/* fx-hlfps: the records of a named (or timed-out) request. */
static void lease_hot_print(void)
{
    /* user_samples, not user=: the log collection's schema treats a user=
     * value as personal and replaces it (scripts/gen_log_schema.py
     * PERSONAL_KEYS, fx-hlfpsmerge). */
    klog_periodic("[prof-hot] pid=%u tid=%u window_ms=%u samples=%u user_samples=%u thread=%u replaced=%u shown=%u",
        lease_hot.asked_pid,lease_hot.tid,lease_hot.window_ms,lease_hot.window_samples,lease_hot.window_user,
        lease_hot.thread_samples,lease_hot.window_replaced,lease_hot.n);
    for (unsigned k=0;k<lease_hot.n;k++) {
        const struct lease_hot_entry *e=&lease_hot.top[k];
        char module[64];unsigned i=0;
        for (;i<sizeof(module)-1 && e->mapped && e->module[i];i++) module[i]=e->module[i];
        module[i]=0;
        if (e->function[0])
            klog_periodic("[prof-hot] pid=%u tid=%u rank=%u samples=%u module=%s rva=%08x function=%s+0x%x",
                lease_hot.asked_pid,lease_hot.tid,k+1,e->count,module,e->address-e->base,e->function,e->offset);
        else
            klog_periodic("[prof-hot] pid=%u tid=%u rank=%u samples=%u module=%s rva=%08x function=-",
                lease_hot.asked_pid,lease_hot.tid,k+1,e->count,i ? module : "unmapped",e->address-e->base);
    }
}
/* fx-hlfps: the request's records once named; after LEASE_HOT_WAIT_MS
 * without a system call of the process (or at the lease's end) with module
 * and RVA from the kernel's module map alone. */
static void lease_hot_poll(uint64_t now,bool ended)
{
    uint32_t f=irq_save();
    uint32_t state=lease_hot.state;
    bool late=state==LEASE_HOT_PENDING && (ended || !w32_profile_symbol || now-lease_hot.asked>=LEASE_HOT_WAIT_MS);
    if (late) lease_hot.state=state=LEASE_HOT_RESOLVING;
    irq_restore(f);
    if (late) {
        for (unsigned k=0;k<lease_hot.n;k++) {
            struct lease_hot_entry *e=&lease_hot.top[k];
            e->function[0]=0;e->offset=0;e->base=0;
            e->mapped=w32_profile_resolve && w32_profile_resolve(lease_hot.asked_pid,e->address,e->module,&e->base);
        }
        state=LEASE_HOT_READY;
    }
    if (state!=LEASE_HOT_READY) return;
    lease_hot_print();
    f=irq_save();lease_hot.state=LEASE_HOT_IDLE;irq_restore(f);
}
/* fx-hlfps: at the end of a 10-second window, the request for the busiest
 * thread's 8 largest buckets (repeated maximum, 8 x 128 comparisons). A
 * request still waiting for its names is printed first with what it has. */
static void lease_hot_select(uint64_t now)
{
    if (now-lease_hot.start<LEASE_HOT_MS) return;
    if (lease_hot.state==LEASE_HOT_PENDING || lease_hot.state==LEASE_HOT_READY) lease_hot_poll(now,true);
    if (lease_hot.state==LEASE_HOT_IDLE) {
        unsigned busiest=LEASE_HOT_THREADS;
        for (unsigned t=0;t<LEASE_HOT_THREADS;t++)
            if (lease_hot.threads[t].count && (busiest==LEASE_HOT_THREADS || lease_hot.threads[t].count>lease_hot.threads[busiest].count))
                busiest=t;
        if (busiest<LEASE_HOT_THREADS) {
            const uint32_t tid=lease_hot.threads[busiest].tid;
            unsigned n=0;
            for (;n<LEASE_HOT_PRINT;n++) {
                unsigned best=LEASE_HOT_SLOTS;
                for (unsigned i=0;i<LEASE_HOT_SLOTS;i++)
                    if (lease_hot.buckets[i].count && lease_hot.buckets[i].tid==tid &&
                        (best==LEASE_HOT_SLOTS || lease_hot.buckets[i].count>lease_hot.buckets[best].count)) best=i;
                if (best==LEASE_HOT_SLOTS) break;
                lease_hot.top[n]=(struct lease_hot_entry){.address=lease_hot.buckets[best].address,
                                                          .count=lease_hot.buckets[best].count};
                lease_hot.buckets[best].count=0;
            }
            lease_hot.asked_pid=lease_hot.pid;lease_hot.tid=tid;lease_hot.n=n;
            lease_hot.thread_samples=lease_hot.threads[busiest].count;
            lease_hot.window_samples=lease_hot.samples;lease_hot.window_user=lease_hot.user;
            lease_hot.window_replaced=lease_hot.replaced;
            lease_hot.window_ms=now-lease_hot.start>UINT32_MAX ? UINT32_MAX : (uint32_t)(now-lease_hot.start);
            lease_hot.asked=now;
            uint32_t f=irq_save();lease_hot.state=LEASE_HOT_PENDING;irq_restore(f);
        }
    }
    memset(lease_hot.buckets,0,sizeof(lease_hot.buckets));
    memset(lease_hot.threads,0,sizeof(lease_hot.threads));
    lease_hot.samples=lease_hot.user=lease_hot.replaced=lease_hot.threads_other=0;
    lease_hot.start=now;
}
/* Selection of the largest entries by repeated maximum: at most 10 x 64 and
 * 12 x 128 comparisons once a second on the cpustat thread, outside the IRQ. */
static void lease_prof_users_report(uint32_t pid,struct lease_prof_window *p) {
    for (unsigned k=0;k<LEASE_USER_PRINT;k++) {
        unsigned best=LEASE_USER_SLOTS;
        for (unsigned i=0;i<LEASE_USER_SLOTS;i++)
            if (p->users[i].count && (best==LEASE_USER_SLOTS || p->users[i].count>p->users[best].count)) best=i;
        if (best==LEASE_USER_SLOTS) break;
        char module[64]="unmapped";uint32_t base=0;
        bool mapped=w32_profile_resolve && w32_profile_resolve(pid,p->users[best].address,module,&base);
        klog_periodic("[prof] pid=%u tid=%u module=%s rva=%08x samples=%u mapped=%u dropped=%u",
            pid,p->users[best].tid,module,p->users[best].address-base,p->users[best].count,mapped?1u:0u,p->user_dropped);
        p->users[best].count=0;
    }
}
static void lease_prof_report(uint32_t pid,struct lease_prof_window *p)
{
    char text[200]; unsigned n=0;
    text[0]=0;
    for (unsigned k=0;k<LEASE_PROF_PRINT;k++) {
        unsigned best=LEASE_PROF_SLOTS;
        for (unsigned i=0;i<LEASE_PROF_SLOTS;i++)
            if (p->pages[i].count && (best==LEASE_PROF_SLOTS || p->pages[i].count>p->pages[best].count)) best=i;
        if (best==LEASE_PROF_SLOTS) break;
        int r=ksnprintf(text+n,sizeof(text)-n,"%s%08x:%u",k ? "," : "",p->pages[best].page,p->pages[best].count);
        if (r<0 || (unsigned)r>=sizeof(text)-n) break;
        n+=(unsigned)r; p->pages[best].count=0;
    }
    klog_periodic("[3d] prof pid=%u samples=%u user=%u kernel=%u replaced=%u top=%s",
        pid,p->samples,p->user,p->kernel,p->replaced,n ? text : "-");
    n=0; text[0]=0;
    for (unsigned k=0;k<LEASE_LINE_PRINT;k++) {
        unsigned best=LEASE_LINE_SLOTS;
        for (unsigned i=0;i<LEASE_LINE_SLOTS;i++)
            if (p->lines[i].count && (best==LEASE_LINE_SLOTS || p->lines[i].count>p->lines[best].count)) best=i;
        if (best==LEASE_LINE_SLOTS) break;
        int r=ksnprintf(text+n,sizeof(text)-n,"%s%08x:%u",k ? "," : "",p->lines[best].line,p->lines[best].count);
        if (r<0 || (unsigned)r>=sizeof(text)-n) break;
        n+=(unsigned)r; p->lines[best].count=0;
    }
    klog_periodic("[3d] prof64 pid=%u replaced=%u top=%s",pid,p->lines_replaced,n ? text : "-");
    n=0; text[0]=0;
    for (unsigned k=0;k<LEASE_TASK_PRINT;k++) {
        unsigned best=LEASE_TASK_SLOTS;
        for (unsigned i=0;i<LEASE_TASK_SLOTS;i++)
            if (p->tasks[i].group && p->tasks[i].user+p->tasks[i].kernel &&
                (best==LEASE_TASK_SLOTS || p->tasks[i].user+p->tasks[i].kernel>p->tasks[best].user+p->tasks[best].kernel)) best=i;
        if (best==LEASE_TASK_SLOTS) break;
        int r=ksnprintf(text+n,sizeof(text)-n,"%s%c:%s#%u:%u/%u",k ? "," : "",p->tasks[best].group,
            p->tasks[best].name,p->tasks[best].id,p->tasks[best].user,p->tasks[best].kernel);
        if (r<0 || (unsigned)r>=sizeof(text)-n) break;
        n+=(unsigned)r; p->tasks[best].user=p->tasks[best].kernel=0;
    }
    klog_periodic("[3d] tasks pid=%u other=%u top=%s",pid,p->tasks_other,n ? text : "-");
    n=0; text[0]=0;
    for (unsigned k=0;k<LEASE_OP_PRINT;k++) {
        unsigned best=LEASE_OP_SLOTS;
        for (unsigned i=0;i<LEASE_OP_SLOTS;i++)
            if (p->ops[i].count && (best==LEASE_OP_SLOTS || p->ops[i].count>p->ops[best].count)) best=i;
        if (best==LEASE_OP_SLOTS) break;
        int r=ksnprintf(text+n,sizeof(text)-n,"%s%u.%u:%u/%u",k ? "," : "",p->ops[best].key>>16,
            p->ops[best].key&0xFFFFu,p->ops[best].count,p->ops[best].ms);
        if (r<0 || (unsigned)r>=sizeof(text)-n) break;
        n+=(unsigned)r; p->ops[best].count=0;
    }
    klog_periodic("[3d] ops pid=%u other=%u top=%s",pid,p->ops_other,n ? text : "-");
    if (p->vm.runtime || p->vm.commit || p->vm.reserve || p->vm.app || p->vm.release || p->vm.decommit || p->vm.failed)
        klog_periodic("[3d] vm pid=%u runtime=%u commit=%u reserve=%u app=%u release=%u decommit=%u failed=%u "
            "page=%u small=%u large=%u alloc_kib=%u",pid,p->vm.runtime,p->vm.commit,p->vm.reserve,p->vm.app,
            p->vm.release,p->vm.decommit,p->vm.failed,p->vm.page,p->vm.small,p->vm.large,p->vm.kib);
    /* fx-q3cpu3: every sample by region (16 x 4096 comparisons a second). */
    if (p->samples) {
        uint32_t exe=0,dll=0,gate=0,kernel=0,shown=0;
        for (unsigned i=0;i<LEASE_REGION_SLOTS;i++) {
            const uint32_t c=p->regions[i];
            if (i<0x100u) exe+=c; else if (i<0x7FEu) dll+=c; else if (i<0x800u) gate+=c; else kernel+=c;
        }
        n=0; text[0]=0;
        for (unsigned k=0;k<LEASE_REGION_PRINT;k++) {
            unsigned best=LEASE_REGION_SLOTS;
            for (unsigned i=0;i<LEASE_REGION_SLOTS;i++)
                if (p->regions[i] && (best==LEASE_REGION_SLOTS || p->regions[i]>p->regions[best])) best=i;
            if (best==LEASE_REGION_SLOTS) break;
            int r=ksnprintf(text+n,sizeof(text)-n,"%s%03x:%u",k ? "," : "",best,(unsigned)p->regions[best]);
            if (r<0 || (unsigned)r>=sizeof(text)-n) break;
            n+=(unsigned)r; shown+=p->regions[best]; p->regions[best]=0;
        }
        klog_periodic("[3d] prof-regions pid=%u samples=%u exe=%u dll=%u gate=%u kernel=%u rest=%u top=%s",
            pid,p->samples,exe,dll,gate,kernel,exe+dll+gate+kernel-shown,n ? text : "-");
    }
    if (p->cpu_calls) {   /* fx-hlperf2: last, after the profile records */
        char cpu[2][LEASE_CPU_LIST]; unsigned m[2]={0,0},line=0;
        cpu[0][0]=cpu[1][0]=0;
        for (unsigned k=0;k<LEASE_CPU_PRINT;k++) {
            unsigned best=LEASE_CPU_SLOTS;
            for (unsigned i=0;i<LEASE_CPU_SLOTS;i++)
                if (p->cpu[i].count && (best==LEASE_CPU_SLOTS || p->cpu[i].cycles>p->cpu[best].cycles)) best=i;
            if (best==LEASE_CPU_SLOTS) break;
            char item[64];
            int r=ksnprintf(item,sizeof(item),"%u.%u:%u/%llu/%llu",p->cpu[best].key>>16,p->cpu[best].key&0xFFFFu,
                p->cpu[best].count,(unsigned long long)(p->cpu[best].cycles*1000/per_ms()),
                (unsigned long long)(p->cpu[best].max*1000/per_ms()));
            p->cpu[best].count=0;
            if (r<0 || (unsigned)r>=sizeof(item)) break;
            if (m[line]+(m[line] ? 1u : 0u)+(unsigned)r>=LEASE_CPU_LIST && ++line==2) break;
            r=ksnprintf(cpu[line]+m[line],LEASE_CPU_LIST-m[line],"%s%s",m[line] ? "," : "",item);
            m[line]+=(unsigned)r;
        }
        klog_periodic("[3d] ops-cpu pid=%u calls=%u cpu_us=%llu tail_us=%llu tail_max_us=%llu other_us=%llu top=%s",
            pid,p->cpu_calls,(unsigned long long)(p->cpu_cycles*1000/per_ms()),
            (unsigned long long)(p->cpu_tail*1000/per_ms()),(unsigned long long)(p->cpu_tail_max*1000/per_ms()),
            (unsigned long long)(p->cpu_other*1000/per_ms()),m[0] ? cpu[0] : "-");
        if (m[1]) klog_periodic("[3d] ops-cpu pid=%u more=%s",pid,cpu[1]);
    }
}
static void lease_crt_report(const struct lease_cpu_window *w,struct lease_prof_window *p,uint64_t end)
{
    if (!w->crt_base && !p->crt_hits && !p->crt_missed && (!w->crt_failed || w->crt_reported)) return;
    klog_periodic("[prof-hot] pid=%u crt=%08x window_ms=%llu hits=%u missed=%u",
        w->pid,w->crt_base,end-w->start,p->crt_hits,p->crt_missed);
    for (unsigned rank=1;rank<=8;rank++) {
        struct lease_crt_entry *best=p->callers;
        for (unsigned i=1;i<LEASE_CRT_SLOTS;i++)
            if (p->callers[i].count>best->count) best=&p->callers[i];
        if (!best->count) break;
        char module[64];uint32_t base;
        bool mapped=w32_profile_resolve && w32_profile_resolve(w->pid,best->address,module,&base);
        klog_periodic("[prof-hot] pid=%u rank=%u caller=%08x samples=%u memmove=%u memcpy=%u memcmp=%u module=%s rva=%08x",
            w->pid,rank,best->address,best->count,best->move,best->copy,best->compare,
            mapped ? module : "unmapped",mapped ? best->address-base : 0);
        best->count=0;
    }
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
        .generation=w.generation,.active=w.active,.start=end,.crt_base=w.crt_base,
        .crt_reported=w.crt_reported || w.crt_failed};
    static struct lease_prof_window prof;
    prof=lease_prof;
    memset(&lease_prof,0,sizeof(lease_prof));   /* in place: the window holds the 8 KiB region table */
    irq_restore(f);
    klog_periodic("[3d] cpu pid=%u token=%u generation=%u start_ms=%llu end_ms=%llu game_us=%llu desktop_us=%llu display_us=%llu ended=%u",
        w.pid,w.token,w.generation,w.start,end,w.game*1000/per_ms(),
        w.desktop_cpu*1000/per_ms(),w.display*1000/per_ms(),w.ended);
    klog_periodic("[3d] calls pid=%u syscalls=%llu wall_ms=%llu user_ms=%u kernel_ms=%u faults=%llu barriers=%llu barrier_us=%llu reads=%u writes=%u seeks=%u flushes=%u",
        w.pid,w.calls,w.wall_ms,w.user_ms,w.kernel_ms,w.faults,w.barriers,w.barrier_us,w.reads,w.writes,w.seeks,w.flushes);
    if (w.leaf[0]) klog_periodic("[3d] io pid=%u action=%u flags=%08x last_leaf=%s",w.pid,w.action,w.flags,w.leaf);
    lease_crt_report(&w,&prof,end);
    lease_hot_merge(w.pid,&prof,w.start);   /* fx-hlfps: before the report takes the buckets */
    lease_hot_poll(end,w.ended);
    lease_hot_select(end);
    if (w.ended) lease_hot_poll(end,true);   /* no later turn names an ended lease's request */
    lease_prof_users_report(w.pid,&prof);
    lease_prof_report(w.pid,&prof);
    if (w32_render3d_submit_report) w32_render3d_submit_report(w.pid);
}
