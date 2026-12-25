/* Native desktop/file/sleep calls of a Win32 thread use the same policy.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/w32_objects.h>
#include <ciuki/w32_core.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include "../../../src/kernel/proc/win32/latency.h"
void w32_cpu_call(struct proc_thread *t,uint32_t op,uint32_t a) { (void)t;(void)op;(void)a; }
struct task *g_current;
volatile uint64_t g_ticks;
static struct proc_thread thread;
static unsigned slow,calls,delay_ms=300;
static char last[512];
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"native latency line %u: %s\n",__LINE__,#x); exit(1); } } while (0)
void klog(const char *fmt,...) {
    va_list ap;va_start(ap,fmt);vsnprintf(last,sizeof(last),fmt,ap);va_end(ap);
    slow+=strstr(last,"syscall-slow ")!=NULL;
}
struct proc_thread *proc_thread_for(const struct task *task) { return task==g_current?&thread:NULL; }
uint64_t w32_now(void) { return g_ticks; }
static uint32_t irq_save(void) { return 0; }      /* fx-acc10: the longest-call update */
static void irq_restore(uint32_t flags) { (void)flags; }
uint32_t channel_peer_pid(struct process *p,int32_t fd) { return p && fd==5 ? 33 : 0; } /* fx-q3ping */
/* fx-gtad3d rounds 3-4: the hooks tail also holds the End Task report
 * (w32_stop_report and its stop_frames/stop_site/stop_address readers).
 * This fixture tests the latency policy only and never asks for that
 * report: a call into any of its kernel services fails the test. Its own
 * fixture is tests/host/win32/kernel_exit_threads_test.inc. */
#define STOP_REPORT_UNUSED(name) do { fprintf(stderr,"native latency: unexpected %s\n",name); exit(1); } while (0)
struct proc_thread *proc_thread_slot(unsigned slot) { (void)slot; STOP_REPORT_UNUSED("proc_thread_slot"); }
struct proc_thread *proc_thread_find(struct process *p,uint32_t tid) { (void)p;(void)tid; STOP_REPORT_UNUSED("proc_thread_find"); }
bool task_alive(const struct task *t) { (void)t; STOP_REPORT_UNUSED("task_alive"); }
struct ua_extent *ua_find(const struct uaddr *u,uint32_t address) { (void)u;(void)address; STOP_REPORT_UNUSED("ua_find"); }
int ua_user_read_resident(const struct uaddr *u,void *dst,uint32_t src,uint32_t bytes)
{ (void)u;(void)dst;(void)src;(void)bytes; STOP_REPORT_UNUSED("ua_user_read_resident"); }
#include "syscall_latency_policy.inc"
void w32_native_call_begin(const struct trap_frame *,uint64_t *,uint64_t *) __attribute__((weak));
void w32_native_call_end(uint32_t,uint64_t,uint64_t) __attribute__((weak));
/* fx-suitereds: the hooks test the queue-status refresh (fx-q3msg) through
 * the same weak reference as syscall.c; this fixture has no message queue. */
#pragma weak w32_status_process
#include "native_latency_hooks.inc"
static void syscall_dispatch_inner(struct trap_frame *tf) {
    calls++;g_ticks+=delay_ms;g_current->blocked_ticks+=delay_ms;tf->eax=123;
}
#include "native_latency_dispatch.inc"
int main(void) {
    struct task task={.id=56,.win32=true};struct process process={.pid=12};
    g_current=&task;thread=(struct proc_thread){.tid=23,.process=&process,.task=&task};
    struct trap_frame tf={.eax=CIUKI_SYS_CHANNEL_RECV};
    syscall_dispatch(&tf);
    CHECK(slow==0 && calls==1 && tf.eax==123 && task.w32_wait_kind==6);
    delay_ms=100;tf.eax=CIUKI_SYS_SLEEP_MS;tf.ebx=100;syscall_dispatch(&tf);
    CHECK(slow==0 && calls==2 && tf.eax==123 && !task.w32_wait_kind);
    delay_ms=300;tf.eax=CIUKI_SYS_W32;syscall_dispatch(&tf);CHECK(slow==0 && calls==3);
    task.win32=false;tf.eax=CIUKI_SYS_CHANNEL_RECV;syscall_dispatch(&tf);
    CHECK(slow==0 && calls==4 && tf.eax==123);
    task.win32=true;
    delay_ms=1250;tf=(struct trap_frame){.eax=CIUKI_SYS_SLEEP_MS,.ebx=1000};syscall_dispatch(&tf);CHECK(!slow);
    delay_ms=1251;tf=(struct trap_frame){.eax=CIUKI_SYS_SLEEP_MS,.ebx=1000};syscall_dispatch(&tf);
    CHECK(slow==1 && strstr(last,"name=Sleep"));
    delay_ms=1000;tf=(struct trap_frame){.eax=CIUKI_SYS_POLL,.edx=1000};syscall_dispatch(&tf);CHECK(slow==1);
    delay_ms=1251;tf=(struct trap_frame){.eax=CIUKI_SYS_POLL,.edx=1000};syscall_dispatch(&tf);CHECK(slow==2);
    delay_ms=300;tf=(struct trap_frame){.eax=CIUKI_SYS_CHANNEL_RECV,.edx=1};syscall_dispatch(&tf);
    CHECK(slow==3 && strstr(last,"name=IPCReceive")); /* nonblocking receive */
    tf=(struct trap_frame){.eax=CIUKI_SYS_CHANNEL_SEND};syscall_dispatch(&tf);
    CHECK(slow==4 && strstr(last,"name=IPCSend")); /* transport transaction */
    /* fx-q3ping: a channel call names its peer; other calls clear it. */
    delay_ms=300;tf=(struct trap_frame){.eax=CIUKI_SYS_CHANNEL_SEND,.ebx=5};syscall_dispatch(&tf);
    CHECK(slow==5 && strstr(last,"name=IPCSend") && strstr(last," peer=33") && task.w32_call_peer==33);
    tf=(struct trap_frame){.eax=CIUKI_SYS_SLEEP_MS,.ebx=1};syscall_dispatch(&tf);
    CHECK(slow==6 && strstr(last,"name=Sleep") && strstr(last," peer=0") && !task.w32_call_peer);
    puts("PASS Win32 native syscall attribution: IPCReceive, blocked time, short Sleep, no double record for call 96, native callers unchanged");
    return 0;
}
