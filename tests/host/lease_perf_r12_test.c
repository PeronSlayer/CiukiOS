/* IRQ user samples are per thread, bounded, and resolved only by the worker.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/process.h>
volatile uint64_t g_ticks;
static unsigned profiles,resolves,records;
static int in_irq;
static uint32_t irq_save(void) { return 0; }
static void irq_restore(uint32_t f) {(void)f;}
static uint64_t per_ms(void) {return 1000;}
void cpu_account(void) {}
bool w32_profile_resolve(uint32_t pid,uint32_t address,char module[64],uint32_t *base) __attribute__((weak));
bool w32_profile_resolve(uint32_t pid,uint32_t address,char module[64],uint32_t *base) {
    assert(!in_irq && pid==53 && address>=0x76000000u && address<0x76100000u);
    strcpy(module,"user32.dll");*base=0x76000000u;resolves++;return true;
}
void klog_periodic(const char *format,...) {
    assert(!in_irq);records++;
    if (strncmp(format,"[prof] ",7)) return;
    char line[256];va_list ap;va_start(ap,format);vsnprintf(line,sizeof(line),format,ap);va_end(ap);
    assert(strstr(line,"pid=53") && strstr(line,"module=user32.dll") && strstr(line,"mapped=1"));
    assert(strstr(line,"tid=93") || strstr(line,"tid=94"));
    if (!profiles) assert(strstr(line,"tid=94") && strstr(line,"rva=00012040 samples=9"));
    if (profiles==1) assert(strstr(line,"tid=93") && strstr(line,"rva=00012040 samples=5"));
    profiles++;puts(line);
}
#ifndef LEASE_PERF_SOURCE
#define LEASE_PERF_SOURCE "../../src/kernel/core/lease_perf.inc"
#endif
#include LEASE_PERF_SOURCE
int main(void) {
    struct process process={.pid=53},other={.pid=54};
    struct task a={.id=1,.process=&process},b={.id=2,.process=&process},c={.id=3,.process=&other};
    struct proc_thread first={.tid=93,.task=&a},second={.tid=94,.task=&b};
    a.proc_thread=&first;b.proc_thread=&second;
    lease_perf_begin(53,9,1,1);lease_perf_charge(&a,1000);
    in_irq=1;
    for (unsigned i=0;i<5;i++) lease_perf_sample(&a,true,0x76012044);
    for (unsigned i=0;i<9;i++) lease_perf_sample(&b,true,0x7601207c);
    for (unsigned i=0;i<20;i++) lease_perf_sample(&a,false,0xc0010000);
    for (unsigned i=0;i<20;i++) lease_perf_sample(&c,true,0x76012044);
    in_irq=0;assert(!resolves && !records);
    g_ticks=1000;lease_perf_poll();assert(profiles==2 && resolves==2);
    unsigned previous=profiles;
    in_irq=1;for (unsigned i=0;i<300;i++) lease_perf_sample(&a,true,0x76000000u+64*i);in_irq=0;
    g_ticks=2000;lease_perf_poll();assert(profiles-previous<=8);
    lease_perf_end(1);previous=profiles;
    in_irq=1;lease_perf_sample(&a,true,0x76012044);in_irq=0;
    g_ticks=3000;lease_perf_poll();assert(profiles==previous);
    puts("PASS fx-hlmenu6 r12 per-thread user sampling, resolver outside IRQ, 8 records/second, lease lifetime");
}
