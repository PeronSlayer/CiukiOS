/* Native presenter wait/accounting replay; no Linux futex replacement.
 * Production process, dispatcher wrapper, proc_syscall and word-wait queue;
 * only clock/scheduling, RAM and the serial sink are host adapters.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main proc_fixture_main
#include "proc_test.c"
#undef main
#include <stdarg.h>
#include <ciuki/w32_objects.h>
#include <ciuki/w32_core.h>
#include "../../../src/kernel/proc/win32/latency.h"

static unsigned slow_records, summary_records, wait_turns;
static uint64_t blocked_ms, runnable_ms;
static uint32_t wait_word;
static bool timeout_wait;
static char last_record[512];

void klog(const char *fmt, ...)
{
    /* Reject admission itself, before any formatting/serial work. A sink
     * that sleeps here would delay the background presenter's next scan. */
    if (strstr(fmt,"syscall-slow ") || strstr(fmt,"syscall-suppressed "))
        CHECK(!proc_thread_for(g_current)->background);
    va_list ap;
    va_start(ap,fmt);
    vsnprintf(last_record,sizeof(last_record),fmt,ap);
    va_end(ap);
    slow_records+=strstr(fmt,"syscall-slow ")!=NULL;
    summary_records+=strstr(fmt,"syscall-suppressed ")!=NULL;
}
uint64_t w32_now(void) { return g_ticks; }
uint32_t channel_peer_pid(struct process *p,int32_t fd) { (void)p;(void)fd;return 0; }
/* fx-gtaload (b69b50cd6): w32_latency_record charges the call to the process
 * CPU window (cpu_window.inc); no CPU window here, as in the sibling latency
 * fixtures (tests/host/win32/syscall_latency_test.c). */
void w32_cpu_call(struct proc_thread *t,uint32_t op,uint32_t a) { (void)t;(void)op;(void)a; }
#pragma weak w32_status_process
#include "syscall_latency_policy.inc"
void w32_native_call_begin(const struct trap_frame *,uint64_t *,uint64_t *) __attribute__((weak));
void w32_native_call_end(uint32_t,uint64_t,uint64_t) __attribute__((weak));
#include "native_latency_hooks.inc"

static void syscall_dispatch_inner(struct trap_frame *tf)
{
    /* Keep the native syscall implementation, including its argument
     * validation and actual proc_wait_word call. Only inject runnable work
     * to test a genuinely slow operation independently of deliberate waits. */
    tf->eax=(uint32_t)proc_syscall(tf);
    g_ticks+=runnable_ms;
}
#include "native_latency_dispatch.inc"

static void scheduled_wait(void)
{
    CHECK(g_current->sys_inside && g_current->sys_last_nr==CIUKI_SYS_WAIT_WORD);
    CHECK(g_current->state==T_BLOCKED && g_current->wait_kind==HT_WAIT_WORD);
    CHECK(proc_thread_for(g_current)->word_wait.queued);
    wait_turns++;
    /* schedule() already advances the clock by one tick. Charge exactly
     * the same blocked interval as the real scheduler would at wakeup. */
    g_ticks+=blocked_ms-1;
    g_current->blocked_ticks+=blocked_ms;
    if (g_current->w32_deliberate_wait) g_current->deliberate_blocked_ticks+=blocked_ms;
    if (!timeout_wait) CHECK(proc_wake_word(wait_word,1)==1);
}
static void native_wait(bool timed)
{
    struct ciuki_timespec deadline={.tv_sec=(int64_t)((g_ticks+blocked_ms)/1000),
        .tv_nsec=(int32_t)((g_ticks+blocked_ms)%1000)*1000000};
    CHECK(!ua_write(proc_current()->memory,wait_word+16,&deadline,sizeof(deadline)));
    /* These are the register arguments used by USER's wait_for_work:
     * sequence address/value, optional absolute deadline, MONOTONIC. */
    struct trap_frame tf={.eax=CIUKI_SYS_WAIT_WORD,.ebx=wait_word,.ecx=0,
        .edx=timed ? wait_word+16 : 0,.esi=CLOCK_MONOTONIC};
    timeout_wait=timed;
    unsigned turns=wait_turns;
    uint64_t start=g_ticks;
    on_schedule=scheduled_wait;
    syscall_dispatch(&tf);
    on_schedule=NULL;
    CHECK((int32_t)tf.eax==(timed ? -ETIMEDOUT : 0));
    CHECK(wait_turns==turns+1 && g_ticks-start==blocked_ms+runnable_ms);
    CHECK(!proc_thread_for(g_current)->word_wait.queued && !g_current->sys_inside);
    CHECK(!g_current->w32_deliberate_wait);
    CHECK(g_current->w32_activity_long_op==W32_NATIVE_DIAGNOSTIC &&
          g_current->w32_activity_long_action==CIUKI_SYS_WAIT_WORD);
}
static void native_pid(void)
{
    struct trap_frame tf={.eax=CIUKI_SYS_GETPID};
    syscall_dispatch(&tf);
    CHECK(tf.eax==proc_current()->pid && !g_current->sys_inside);
}
int main(int argc,char **argv)
{
    CHECK(argc==2);
    ram=calloc(HOST_PAGES,PAGE_SIZE);CHECK(ram);
    g_current=&controller;controller.state=T_RUNNING;proc_init();
    unsigned baseline_pages=pages_used,baseline_heap=heap_blocks;
    struct process *p;
    struct proc_thread *foreground=make_process(proc_supervisor(),&p),*background;
    CHECK(!proc_thread_prepare(p,CIUKI_IMAGE_BASE,0,0,0,0,0,false,&background));
    background->background=true; /* production flag set on presenter entry */
    foreground->task->win32=background->task->win32=true;
    wait_word=CIUKI_IMAGE_BASE+PAGE_SIZE;
    put_word(p->memory,wait_word,0);
    g_current=foreground->task;g_current->state=T_RUNNING;g_ticks=1000;
    blocked_ms=600;
    const char *which=argv[1];
    if (!strcmp(which,"wait-classification")) {
        native_wait(false);CHECK(slow_records==0);
        native_wait(true);CHECK(slow_records==0);
        CHECK(g_current->deliberate_blocked_ticks==1200);
        /* Time outside the queue remains diagnostic, even for a word wait. */
        runnable_ms=251;native_wait(false);
        CHECK(slow_records==1 && strstr(last_record,"blocked_ms=600 "));
    } else if (!strcmp(which,"foreground")) {
        runnable_ms=300;native_pid();
        CHECK(slow_records==1 && strstr(last_record,"ms=300 "));
        g_current->w32_slow_suppressed=3;g_current->w32_slow_max=400;
        g_ticks+=2000;runnable_ms=0;native_pid();
        CHECK(summary_records==1 && strstr(last_record,"count=3 max_ms=400"));
        CHECK(!g_current->w32_slow_suppressed);
    } else {
        g_current=background->task;g_current->state=T_RUNNING;
        if (!strcmp(which,"background-wait")) {
            native_wait(false);native_wait(true);
            CHECK(!g_current->w32_slow_suppressed && !slow_records && !summary_records);
            CHECK(g_current->deliberate_blocked_ticks==1200);
        } else if (!strcmp(which,"background-summary")) {
            /* A thread can be registered after it already suppressed calls.
             * Even a fast syscall crossing the window must not emit them. */
            g_current->w32_slow_window=1;g_current->w32_slow_suppressed=3;
            g_current->w32_slow_max=400;g_ticks=3000;native_pid();
            CHECK(!slow_records && !summary_records);
            CHECK(g_current->w32_slow_suppressed==3 && g_current->w32_slow_max==400);
        } else {
            CHECK(!strcmp(which,"background-latency"));
            runnable_ms=300;native_pid();
            CHECK(!slow_records && !summary_records && g_current->w32_slow_suppressed==1);
            CHECK(g_current->w32_slow_max==300 && g_current->w32_activity_long_ms==300);
            /* Crossing multiple windows never drains records on this thread. */
            for (unsigned i=0;i<10;i++) {g_ticks+=2000;native_pid();}
            CHECK(g_current->w32_slow_suppressed==11 && !summary_records);
            g_current->w32_slow_suppressed=UINT32_MAX;
            runnable_ms=(uint64_t)UINT32_MAX+1;native_pid();
            CHECK(g_current->w32_slow_suppressed==UINT32_MAX && g_current->w32_slow_max==UINT32_MAX);
        }
        /* A distinct foreground task still reports after background work. */
        g_current=foreground->task;g_current->state=T_RUNNING;runnable_ms=300;native_pid();
        CHECK(slow_records==1 && !summary_records);
    }
    stop_collect(p);
    CHECK(pages_used==baseline_pages && heap_blocks==baseline_heap);
    free(ram);
    printf("PASS fx-hlmenu9 round6 %s native_wait_turns=%u foreground_slow=%u summaries=%u\n",
        which,wait_turns,slow_records,summary_records);
    return 0;
}
