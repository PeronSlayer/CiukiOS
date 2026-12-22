/* fx-hlfps item 4: the lease profiler's 10-second hot list of the busiest
 * thread, named in the process's own context, bounded, printed by the worker.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/process.h>
volatile uint64_t g_ticks;
static int in_irq, in_call;
static unsigned symbols, resolves, hot;
static char lines[64][256];
static uint32_t irq_save(void) { return 0; }
static void irq_restore(uint32_t f) { (void)f; }
static uint64_t per_ms(void) { return 1000; }
void cpu_account(void) {}
static const char *module_of(uint32_t address, uint32_t *base)
{
    if (address >= 0x70000000u && address < 0x70100000u) { *base = 0x70000000u; return "ntdll.dll"; }
    if (address >= 0x76000000u && address < 0x76100000u) { *base = 0x76000000u; return "user32.dll"; }
    if (address >= 0x00400000u && address < 0x00500000u) { *base = 0x00400000u; return "hl.exe"; }
    return 0;
}
bool w32_profile_resolve(uint32_t, uint32_t, char [64], uint32_t *) __attribute__((weak));
bool w32_profile_symbol(uint32_t, uint32_t, char [64], uint32_t *, char [48], uint32_t *) __attribute__((weak));
/* The worker's module map (proc/win32/diagnostics.c): never in the IRQ. */
bool w32_profile_resolve(uint32_t pid, uint32_t address, char module[64], uint32_t *base)
{
    assert(!in_irq && pid == 62);
    resolves++;
    const char *m = module_of(address, base);
    if (m) strcpy(module, m);
    return m != 0;
}
/* The process-context names: only inside a system call of pid 62. */
bool w32_profile_symbol(uint32_t pid, uint32_t address, char module[64], uint32_t *base, char function[48], uint32_t *offset)
{
    assert(!in_irq && in_call && pid == 62);
    symbols++;
    function[0] = 0; *offset = 0;
    const char *m = module_of(address, base);
    if (!m) return false;
    strcpy(module, m);
    if (!strcmp(m, "ntdll.dll")) { strcpy(function, "w32_ciuki_call"); *offset = address - 0x700372c0u; }
    if (!strcmp(m, "user32.dll")) { strcpy(function, "u32_root"); *offset = address - 0x76012000u; }
    return true; /* hl.exe: known module, no table */
}
static unsigned missing_crt;
void klog_periodic(const char *format, ...)
{
    assert(!in_irq);
    char line[256];
    va_list ap; va_start(ap, format);
    int n = vsnprintf(line, sizeof(line), format, ap);
    va_end(ap);
    assert(n > 0 && n < 240);
    if (strncmp(line, "[prof-hot] ", 11)) return;
    if (strstr(line,"crt=00000000")) { missing_crt++; return; }
    assert(hot < 64);
    strcpy(lines[hot++], line);
    puts(line);
}
#include "../../src/kernel/core/lease_perf.inc"
/* fx-hlperf2's call clock (cpustat.c): the end of a call's body, from
 * which the tail to the user return is measured. The call that names the
 * hot list ends its body twice: before the names and after them, so the
 * names count in neither the call nor its tail (fx-hlfpsmerge). */
static unsigned call_ends;
static uint32_t crt,stack_word,return_pc,reads;
uint32_t w32_profile_crt(uint32_t pid) {
    assert(!in_irq && in_call && pid==62);
    return crt;
}
bool ua_profile_word(struct uaddr *u,uint32_t va,uint32_t *word) {
    assert(in_irq && !u && va==stack_word);
    reads++;
    *word=return_pc;
    return return_pc!=0;
}
uint64_t cpu_call_end(void) { assert(in_call && !in_irq); call_ends++; return 0; }
static struct process game = {.pid = 62}, other = {.pid = 63};
static struct task a = {.id = 1, .process = &game}, b = {.id = 2, .process = &game}, c = {.id = 3, .process = &other};
static struct proc_thread main_thread = {.tid = 109, .task = &a}, gdi_thread = {.tid = 112, .task = &b};
static void second(unsigned spread)
{
    static unsigned shift; /* a new set of addresses every second */
    in_irq = 1;
    for (unsigned i = 0; i < 50; i++) lease_perf_sample(&a, true, 0x700372c4u);
    for (unsigned i = 0; i < 30; i++) lease_perf_sample(&a, true, 0x76012010u);
    for (unsigned i = 0; i < 20; i++) lease_perf_sample(&a, true, 0x00412344u);
    for (unsigned i = 0; i < spread; i++) lease_perf_sample(&a, true, 0x00420000u + 64 * (i + shift));
    shift += spread;
    for (unsigned i = 0; i < 10; i++) lease_perf_sample(&b, true, 0x72088940u);
    for (unsigned i = 0; i < 40; i++) lease_perf_sample(&c, true, 0x700372c4u);  /* another process */
    in_irq = 0;
    g_ticks += 1000;
    lease_perf_poll();
}
static void call(uint32_t pid)
{
    in_call = 1;
    lease_perf_syscall(pid, 0, W32_COUNTER, 0);
    in_call = 0;
}
int main(void)
{
    setbuf(stdout, NULL);
    a.proc_thread = &main_thread; b.proc_thread = &gdi_thread;
    g_ticks = 5000;
    lease_perf_begin(62, 9, 1, 1);
    lease_perf_charge(&a, 1000);
    /* Nothing before ten seconds; no name is asked in the IRQ or the worker. */
    for (unsigned s = 0; s < 9; s++) { second(0); call(62); }
    assert(missing_crt==1);
    assert(!hot && !symbols && lease_hot.state == LEASE_HOT_IDLE);
    second(0);
    assert(!hot && lease_hot.state == LEASE_HOT_PENDING && lease_hot.tid == 109 && lease_hot.n == 3);
    /* Another process's call names nothing. */
    call(63);
    assert(!symbols && lease_hot.state == LEASE_HOT_PENDING);
    /* The game's next call names the three buckets, once. */
    unsigned ends = call_ends;
    call(62);
    assert(symbols == 3 && lease_hot.state == LEASE_HOT_READY && call_ends == ends + 2);
    call(62);
    assert(symbols == 3 && call_ends == ends + 3);
    second(0);
    assert(hot == 4 && lease_hot.state == LEASE_HOT_IDLE);
    assert(strstr(lines[0], "[prof-hot] pid=62 tid=109 window_ms=10000 samples=1100 user_samples=1100 thread=1000 replaced=0 shown=3"));
    assert(!strcmp(lines[1], "[prof-hot] pid=62 tid=109 rank=1 samples=500 module=ntdll.dll rva=000372c0 function=w32_ciuki_call+0x0"));
    assert(!strcmp(lines[2], "[prof-hot] pid=62 tid=109 rank=2 samples=300 module=user32.dll rva=00012000 function=u32_root+0x0"));
    assert(!strcmp(lines[3], "[prof-hot] pid=62 tid=109 rank=3 samples=200 module=hl.exe rva=00012340 function=-"));
    /* A process that makes no system call: after 2 s, module and RVA from
     * the worker's map, never the process's memory. */
    for (unsigned s = 0; s < 9; s++) second(0);
    assert(lease_hot.state == LEASE_HOT_PENDING && hot == 4);
    second(0);
    assert(lease_hot.state == LEASE_HOT_PENDING && hot == 4);
    unsigned before = symbols;
    second(0);
    assert(lease_hot.state == LEASE_HOT_IDLE && hot == 8 && symbols == before && resolves);
    assert(strstr(lines[4], "window_ms=10000") && strstr(lines[4], "shown=3"));
    assert(!strcmp(lines[5], "[prof-hot] pid=62 tid=109 rank=1 samples=500 module=ntdll.dll rva=000372c0 function=-"));
    assert(!strcmp(lines[7], "[prof-hot] pid=62 tid=109 rank=3 samples=200 module=hl.exe rva=00012340 function=-"));
    /* Bounded: 120 more buckets a second on the main thread, still 8 records
     * and a header, the dropped samples counted. */
    while (lease_hot.state == LEASE_HOT_IDLE) second(120);
    call(62);
    assert(lease_hot.state == LEASE_HOT_READY);
    second(0);
    assert(hot == 17 && strstr(lines[8], "shown=8"));
    unsigned replaced = 0;
    assert(sscanf(strstr(lines[8], "replaced="), "replaced=%u", &replaced) == 1 && replaced > 0);
    assert(strstr(lines[9], "rank=1 samples=500 module=ntdll.dll"));
    /* A lease that ends prints its waiting request with what the map knows. */
    for (unsigned s = 0; s < 10; s++) second(0);
    assert(lease_hot.state == LEASE_HOT_PENDING);
    lease_perf_end(1);
    g_ticks += 1000;
    lease_perf_poll();
    assert(lease_hot.state == LEASE_HOT_IDLE && hot == 21);
    g_ticks += 20000;
    lease_perf_poll();
    assert(hot == 21);
    assert(missing_crt==1);
    /* A second lease. The pinned CRT is relocated, and memcpy tail jumps
     * to memmove. Each interruption has the same entry ESP. */
    crt=0x74000000;
    stack_word=0x10800;
    lease_perf_begin(62,9,2,1);
    call(62);
    in_irq=1;
    return_pc=0x00412345;
    lease_crt_sample(&a,crt+0x4c18b,stack_word,0); /* padding */
    lease_crt_sample(&c,crt+0x4c180,stack_word,0); /* other PID */
    lease_crt_sample(&a,crt+0x4d280,0xfffffffc,36);
    lease_crt_sample(&a,crt+0x4d280,stack_word-44,0);
    assert(!reads);
    for(unsigned i=0;i<20;i++) lease_crt_sample(&a,crt+0x4d280,stack_word-44,stack_word-4);
    lease_crt_sample(&a,crt+0x4d040,stack_word-12,stack_word-4);
    lease_crt_sample(&a,crt+0x4cf90,stack_word-48,stack_word-4);
    lease_crt_sample(&a,crt+0x4c186,stack_word,0);
    lease_crt_sample(&a,crt+0x4c183,stack_word-4,0);
    for(unsigned i=0;i<10;i++) {
        return_pc=0x76012101+i;
        for(unsigned j=0;j<=i;j++) lease_crt_sample(&b,crt+0x4ced0,stack_word,0);
    }
    return_pc=0;
    lease_crt_sample(&b,crt+0x4d050,stack_word,0);
    return_pc=0xc0010000;
    lease_crt_sample(&b,crt+0x4d050,stack_word,0);
    in_irq=0;
    assert(reads==81);
    second(0);
    assert(hot==30 && strstr(lines[21],"crt=74000000 window_ms=1000 hits=79 missed=4"));
    assert(strstr(lines[22],"rank=1 caller=00412345 samples=24 memmove=20 memcpy=2 memcmp=2 module=hl.exe rva=00012345"));
    assert(strstr(lines[23],"rank=2 caller=7601210a samples=10"));
    assert(strstr(lines[29],"rank=8 caller=76012104 samples=4"));
    second(0);
    assert(hot==31 && strstr(lines[30],"hits=0 missed=0"));
    in_irq=1;
    for(unsigned i=0;i<LEASE_CRT_SLOTS+3;i++) {
        return_pc=0x76012101+i;
        lease_crt_sample(&a,crt+0x4d050,stack_word,0);
    }
    in_irq=0;
    second(0);
    assert(hot==40 && strstr(lines[31],"hits=128 missed=3"));
    in_irq=1;
    return_pc=0x00412345;
    unsigned sse2_before=reads;
    const uint32_t sse2[][2]={{0x48218,0},{0x48219,4},{0x4821a,8},{0x482f2,8},
        {0x482f3,4},{0x482f4,0},{0x482f5,8},{0x48304,8},{0x48404,8},{0x48405,4},{0x48406,0}};
    for(unsigned i=0;i<sizeof(sse2)/sizeof(sse2[0]);i++)
        lease_crt_sample(&a,crt+sse2[i][0],stack_word-sse2[i][1],0);
    lease_crt_sample(&a,crt+0x48217,stack_word,0);
    lease_crt_sample(&a,crt+0x48407,stack_word,0);
    in_irq=0;
    assert(reads==sse2_before+11);
    second(0);
    assert(strstr(lines[40],"hits=11 missed=0") && strstr(lines[41],"memmove=11"));
    lease_perf_end(2);
    crt=0;
    lease_perf_begin(62,9,3,1);
    second(0);
    assert(missing_crt==1); /* no probe yet */
    call(62);second(0);call(62);second(0);
    assert(missing_crt==2);
    lease_perf_end(3);
    puts("PASS per-second CRT top eight, exact caller PCs, frame offsets and refused reads");
    puts("PASS fx-hlfps 10-second hot list: busiest thread, names in the process's own call, 2 s fallback, bounded, lease end");
    return 0;
}
