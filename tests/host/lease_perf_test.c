/* Production accounting and frame windows, deterministic clocks. MIT */
#include <assert.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/process.h>
#include "../../src/kernel/drivers/video/drm/frame_perf.h"
volatile uint64_t g_ticks;
static unsigned records;
static char lines[24][256];
static uint32_t irq_save(void) { return 0; }
static void irq_restore(uint32_t f) { (void)f; }
static uint64_t per_ms(void) { return 1000; }
void cpu_account(void) { }
void klog_periodic(const char *format,...)
{
    assert(records<24);
    va_list args; va_start(args,format);
    int n=vsnprintf(lines[records++],256,format,args);
    va_end(args); assert(n>0 && n<256);
}
#include "../../src/kernel/core/lease_perf.inc"
int main(void)
{
    setbuf(stdout,NULL);
    struct drm_frame_perf p={.start=100};
    drm_frame_perf_present(&p,1000);
    assert(p.frames==1 && !p.intervals);
    drm_frame_perf_present(&p,21000);
    drm_frame_perf_present(&p,51000);
    assert(p.frames==3 && p.intervals==2 && p.sum_us==50000 && p.max_us==30000);
    drm_frame_perf_reset(&p,1000100);
    assert(p.last==51000 && !p.frames && !p.intervals && !p.max_us);
    drm_frame_perf_reset(&p,2000100); /* zero-frame window */
    drm_frame_perf_present(&p,2051000);
    assert(p.intervals==1 && p.max_us==2000000 && p.sum_us==2000000);

    struct process game={.pid=53},desktop={.pid=9},other={.pid=7};
    struct task a={.process=&game},b={.process=&desktop},c={.name="display-watchdo"},d={.process=&other};
    g_ticks=100; lease_perf_begin(53,9,77,42);
    lease_perf_charge(&a,400000);lease_perf_charge(&a,200000); /* all game threads */
    lease_perf_charge(&b,70000);lease_perf_charge(&c,110000);lease_perf_charge(&d,900000);
    lease_perf_syscall(53,120);lease_perf_syscall(53,50);lease_perf_syscall(7,900);
    lease_perf_sample(&a,true);lease_perf_sample(&a,false);lease_perf_sample(&d,false);
    lease_perf_fault(53);lease_perf_fault(7);
    lease_perf_file(53,W32_F_READ,0,0);lease_perf_file(53,W32_F_WRITE,3,9000);
    lease_perf_file(53,W32_F_SEEK,0,0);lease_perf_file(53,W32_F_FLUSH,1,3000);
    lease_perf_file(7,W32_F_WRITE,20,90000);
    lease_perf_path(53,W32_F_WRITE,0,"q3config.cfg\nunsafe");
    assert(lease_cpu.game==600000 && lease_cpu.desktop_cpu==70000 && lease_cpu.display==110000);
    assert(lease_cpu.calls==2 && lease_cpu.wall_ms==170 && lease_cpu.faults==1);
    assert(lease_cpu.barriers==4 && lease_cpu.barrier_us==12000);
    lease_perf_poll();assert(!records);
    g_ticks=1100;lease_perf_poll();assert(records==3);
    assert(strstr(lines[0],"game_us=600000 desktop_us=70000 display_us=110000"));
    assert(strstr(lines[1],"syscalls=2 wall_ms=170 user_ms=1 kernel_ms=1 faults=1 barriers=4"));
    assert(strstr(lines[1],"reads=1 writes=1 seeks=1 flushes=1"));
    assert(strstr(lines[2],"last_leaf=q3config.cfg_unsafe"));
    assert(!lease_cpu.game && !lease_cpu.calls && !lease_cpu.leaf[0]);
    g_ticks=2100;lease_perf_poll();assert(records==5); /* idle game still reported */
    lease_perf_end(76);assert(lease_cpu.active);
    lease_perf_fault(53);lease_perf_end(77);assert(!lease_cpu.active);
    lease_perf_fault(53);lease_perf_charge(&a,999);
    g_ticks=2110;lease_perf_poll();assert(records==7 && strstr(lines[5],"ended=1"));
    lease_perf_poll();assert(records==7);
    lease_perf_begin(54,9,78,43);assert(!lease_cpu.calls && !lease_cpu.faults);
    lease_perf_path(54,W32_F_OPEN,0,"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789");
    assert(strlen(lease_cpu.leaf)==47);
    puts("Exclusive 3D: frame windows, zero-frame/stall intervals, CPU groups, syscall/PF/barrier attribution, revocation and bounded records PASS");
}
