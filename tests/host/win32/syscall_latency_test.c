/* Production diagnostic policy; clock and serial sink only are modeled.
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
void w32_cpu_poll(void) {}
static unsigned slow,activity,suppressed;
static char last[512];
static bool irq_off;
static unsigned load_polls;
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"syscall latency line %u: %s\n",__LINE__,#x); exit(1); } } while (0)
void klog(const char *fmt,...) {
    CHECK(!irq_off);
    va_list ap; va_start(ap,fmt); int n=vsnprintf(last,sizeof(last),fmt,ap); va_end(ap);
    CHECK(n>0 && n<=240);
    slow+=strstr(last,"syscall-slow ")!=NULL;
    activity+=strstr(last,"activity ")!=NULL;
    suppressed+=strstr(last,"syscall-suppressed ")!=NULL;
}
volatile uint64_t g_ticks;
static uint32_t irq_save(void) { CHECK(!irq_off); irq_off=true; return 0; }
static void irq_restore(uint32_t flags) { (void)flags; CHECK(irq_off); irq_off=false; }
/* fx-q3ping: the peer process an IPC call waited on, named in the record. */
static struct process registry_process={.pid=33,.name="registry"};
struct process *proc_find(uint32_t pid) { return pid==33 ? &registry_process : NULL; }
void w32_file_load_poll(void) __attribute__((weak));
void w32_file_load_poll(void) { CHECK(!irq_off); load_polls++; }
#include "syscall_latency_policy.inc"
#include "activity_poll.inc"
int main(void) {
    w32_activity_poll(); CHECK(load_polls==1); /* idle processes need snapshots too */
    struct task task={.id=56,.win32=true,.w32_activity_pid=12,.w32_activity_tid=23};
    struct process process={.pid=12,.state=PROC_LIVE};
    struct proc_thread thread={.tid=23,.process=&process,.task=&task};
    /* Missing permanent backing is safe even on the IRQ capture path. */
    struct w32_activity_record *saved_queue=w32_activity_queue;
    w32_activity_queue=NULL;
    task.w32_activity_valid=true;g_ticks=1000;irq_off=true;
    w32_activity_tick(&task);irq_off=false;
    CHECK(w32_activity_dropped==1 && !w32_activity_count && !task.w32_activity_start);
    w32_activity_queue=saved_queue;w32_activity_dropped=0;
    task.w32_activity_valid=false;g_ticks=0;
    w32_latency_begin(&task,0);
    w32_latency_record(&task,&thread,0,250,0,W32_FILE,W32_F_READ); CHECK(!slow);
    task.w32_wait_kind=4; task.blocked_ticks=251;
    w32_latency_record(&task,&thread,0,251,0,W32_FILE,W32_F_READ);
    CHECK(slow==1 && strstr(last,"name=ReadFile") && strstr(last,"wait=transport") && strstr(last,"blocked_ms=251"));
    w32_latency_begin(&task,251); CHECK(!task.w32_wait_kind);
    task.user_ticks=800;task.kernel_ticks=10;
    w32_latency_record(&task,&thread,900,1000,251,W32_COUNTER,0);
    g_ticks=1000; w32_activity_tick(&task); w32_activity_poll();
    CHECK(load_polls==2);
    CHECK(activity==1 && strstr(last,"user_ms=800 kernel_ms=10 blocked_ms=251"));
    for (unsigned i=0;i<10;i++) w32_latency_record(&task,&thread,1000,1300,251,W32_SERVICE,0);
    CHECK(slow==8 && task.w32_slow_suppressed==3 && task.w32_slow_max==300);
    w32_latency_record(&task,&thread,2000,2001,251,W32_COUNTER,0);
    CHECK(suppressed==1 && !task.w32_slow_suppressed && !task.w32_slow_count);
    CHECK(!strcmp(w32_wait_name(0,1,W32_WORD),"lock"));
    CHECK(!strcmp(w32_wait_name(0,1,W32_SERVICE),"server"));
    CHECK(!strcmp(w32_wait_name(0,1,W32_MESSAGE),"message"));
    CHECK(!strcmp(w32_wait_name(0,0,W32_WAIT),"none"));
    CHECK(!strcmp(w32_call_name(W32_OBJECT,W32_OBJ_CLOSE),"CloseHandle"));
    /* fx-hlfix: the ops key names the display action, and a record refused
     * before dispatch is 65534.<operation>, never 0.0. */
    {
        struct ciuki_w32_display_args d={.header={1,sizeof(d),W32_DISPLAY,0},.action=W32_DISPLAY_FRAME};
        uint32_t op=9,act=9;
        w32_record_key(&d,sizeof(d),true,true,&op,&act);
        CHECK(op==W32_DISPLAY && act==W32_DISPLAY_FRAME);
        d.action=W32_DISPLAY_PALETTE;w32_record_key(&d,sizeof(d),true,true,&op,&act);
        CHECK(op==W32_DISPLAY && act==W32_DISPLAY_PALETTE);
        w32_record_key(&d,sizeof(d),true,false,&op,&act);
        CHECK(op==W32_REFUSED_RECORD && act==W32_DISPLAY && !strcmp(w32_call_name(op,act),"Refused"));
        w32_record_key(&d,sizeof(d),false,false,&op,&act);
        CHECK(op==W32_REFUSED_RECORD && act==0);
        struct ciuki_w32_render3d_args r={.header={1,sizeof(r),W32_RENDER3D,0},.action=7};
        w32_record_key(&r,sizeof(r),true,true,&op,&act);
        CHECK(op==W32_RENDER3D && act==7);
        struct ciuki_w32_file_args f={.header={1,sizeof(f),W32_FILE,0},.action=W32_F_READ};
        w32_record_key(&f,sizeof(f),true,true,&op,&act);
        CHECK(op==W32_FILE && act==W32_F_READ && !strcmp(w32_call_name(op,act),"ReadFile"));
        /* fx-gtamenu: a diagnostic is keyed by its kind (11.5 = the
         * protection trace), still named Diagnostic. */
        struct ciuki_w32_diagnostic g={.header={1,sizeof(g),W32_DIAGNOSTIC,0},.kind=CIUKI_W32_DIAG_TRACE};
        w32_record_key(&g,sizeof(g),true,true,&op,&act);
        CHECK(op==W32_DIAGNOSTIC && act==CIUKI_W32_DIAG_TRACE && !strcmp(w32_call_name(op,act),"Diagnostic"));
        g.kind=1;w32_record_key(&g,sizeof(g),true,true,&op,&act);
        CHECK(op==W32_DIAGNOSTIC && act==1);
        task.w32_slow_count=0;
        w32_latency_record(&task,&thread,3000,3400,251,W32_REFUSED_RECORD,W32_DISPLAY);
        CHECK(strstr(last,"name=Refused op=65534 action=513"));
        w32_latency_begin(&task,3400);
    }
    /* Trial waits: exact finite deadlines, events, unbounded server/IPC
     * waits, and actual overruns retain the same diagnostic grammar. */
    struct ciuki_w32_wait_args wait={.header.operation=W32_WAIT,.timeout=1000};
    w32_latency_begin(&task,0); w32_latency_expect(&task,&wait);
    CHECK(!w32_latency_slow(&task,1000,1000));
    CHECK(!w32_latency_slow(&task,1250,1250));
    CHECK(w32_latency_slow(&task,1251,1251));
    CHECK(!w32_latency_slow(&task,800,799)); /* signalled early */
    CHECK(w32_latency_slow(&task,800,549)); /* execution outside wait */
    wait.timeout=W32_INFINITE; w32_latency_expect(&task,&wait);
    CHECK(!w32_latency_slow(&task,7200000,7200000));
    CHECK(w32_latency_slow(&task,7200000,7199749));
    wait.timeout=0; w32_latency_expect(&task,&wait);
    CHECK(w32_latency_slow(&task,251,251)); /* zero-time poll cannot sleep */
    wait.timeout=UINT32_MAX-1; w32_latency_expect(&task,&wait);
    CHECK(!w32_latency_slow(&task,(uint64_t)UINT32_MAX+249,UINT64_MAX));
    CHECK(w32_latency_slow(&task,(uint64_t)UINT32_MAX+250,UINT64_MAX));
    struct ciuki_w32_service_args svc={.header.operation=W32_SERVICE,.action=W32_SVC_WAIT,.pid=1000};
    w32_latency_begin(&task,0);w32_latency_expect(&task,&svc);
    CHECK(!w32_latency_slow(&task,1000,999));
    CHECK(w32_latency_slow(&task,1251,1251));
    svc.pid=W32_INFINITE;w32_latency_expect(&task,&svc);
    CHECK(!w32_latency_slow(&task,3600000,3600000));
    /* img26 BOOT1.LOG:628: action 7 is a deliberate server wait. Its
     * 945 ms outside accounted blocking must still be reported; an on-time
     * blocked wait of the same length must not become a connect delay. */
    svc.pid=5000; w32_latency_expect(&task,&svc);
    CHECK(w32_latency_slow(&task,5149,4204));
    CHECK(!w32_latency_slow(&task,5149,5149));
    svc.action=W32_SVC_CONNECT;w32_latency_begin(&task,0);w32_latency_expect(&task,&svc);
    CHECK(w32_latency_slow(&task,251,251));
    struct ciuki_w32_word_args word={.header.operation=W32_WORD};
    w32_latency_begin(&task,0);w32_latency_expect(&task,&word);
    CHECK(!w32_latency_slow(&task,3600000,3600000));
    word.wake=1;w32_latency_begin(&task,0);w32_latency_expect(&task,&word);
    CHECK(w32_latency_slow(&task,251,251));
    /* Expected waits never consume the slow-record budget or suppression
     * counters. A subsequent file delay still appears. */
    task=(struct task){.id=56}; slow=suppressed=0;
    wait.timeout=1000;
    for (unsigned i=0;i<3600;i++) {
        w32_latency_begin(&task,i*1000); w32_latency_expect(&task,&wait);
        uint64_t before=task.blocked_ticks; task.blocked_ticks+=1000;
        w32_latency_record(&task,&thread,i*1000,(i+1)*1000,before,W32_WAIT,0);
    }
    CHECK(!slow && !suppressed && !task.w32_slow_count);
    w32_latency_begin(&task,3600000);
    w32_latency_record(&task,&thread,3600000,3600251,task.blocked_ticks,W32_FILE,W32_F_READ);
    CHECK(slow==1 && strstr(last,"name=ReadFile"));
    /* Seven seconds of user work without a single syscall return. IRQ0
     * captures bounded records even while the log worker is not running. */
    task=(struct task){.id=56,.win32=true,.w32_activity_pid=12,.w32_activity_tid=23}; activity=0; g_ticks=1000;
    w32_latency_begin(&task,g_ticks);
    for (unsigned i=1;i<=7;i++) {
        task.user_ticks+=i==7?800:1000; g_ticks+=1000;
        irq_off=true; w32_activity_tick(&task); w32_activity_tick(&task); irq_off=false;
        CHECK(w32_activity_count==i && !activity); /* no formatting in IRQ */
    }
    w32_activity_poll(); CHECK(activity==7 && !w32_activity_count);
    CHECK(strstr(last,"user_ms=800 kernel_ms=0 blocked_ms=0"));
    /* A blocked interval becomes completed at wake before this thread can
     * run on IRQ0 again; the next record proves its wait. */
    task.blocked_ticks=1000;g_ticks=9000;
    w32_activity_tick(&task);w32_activity_poll();
    CHECK(activity==8 && strstr(last,"blocked_ms=1000"));
    /* Overflow stays bounded and leaves an honest long next interval. */
    for (unsigned i=0;i<W32_ACTIVITY_CAPACITY;i++) {g_ticks+=1000;w32_activity_tick(&task);}
    CHECK(w32_activity_count==W32_ACTIVITY_CAPACITY);
    g_ticks+=3000;w32_activity_tick(&task);CHECK(w32_activity_dropped==1);
    w32_activity_poll();CHECK(!w32_activity_count && !w32_activity_dropped);
    CHECK(strstr(last,"activity-dropped count=1"));
    w32_activity_tick(&task);
    CHECK(w32_activity_queue[w32_activity_head].end-w32_activity_queue[w32_activity_head].start==3000);
    w32_activity_poll();
    /* fx-acc10: a window that is all blocked time says how much of it was a
     * declared wait and which completed call was longest (the VISE installer
     * on beta-img10: 7 s windows with 2 ms of CPU and no slow syscall). */
    task=(struct task){.id=56,.win32=true,.w32_activity_pid=12,.w32_activity_tid=23}; activity=0; g_ticks=20000;
    w32_latency_begin(&task,g_ticks); w32_latency_expect(&task,&wait);
    CHECK(task.w32_deliberate_wait);
    task.blocked_ticks+=4000; task.deliberate_blocked_ticks+=4000;   /* scheduler: blocked in the wait */
    w32_latency_record(&task,&thread,20000,24000,0,W32_WAIT,0);
    CHECK(!task.w32_deliberate_wait);  /* a later page fault is not this wait */
    w32_latency_begin(&task,24000);
    task.blocked_ticks+=300; task.w32_wait_kind=4;
    w32_latency_record(&task,&thread,24000,24300,task.blocked_ticks-300,W32_FILE,W32_F_READ);
    g_ticks=25000; w32_activity_tick(&task); w32_activity_poll();
    CHECK(activity==1 && strstr(last,"blocked_ms=4300 wait_ms=4000 longest=Wait:257:0:4000"));
    g_ticks=26000; w32_activity_tick(&task); w32_activity_poll();   /* the next window starts empty */
    CHECK(activity==2 && strstr(last,"blocked_ms=0 wait_ms=0") && !strstr(last,"longest="));
    /* fx-q3ping: the longest call of a window was a channel receive from
     * the registry service (acc-quake3 63fa5d2f: 515 ms registry COMMITs). */
    w32_latency_begin(&task,26000); CHECK(!task.w32_call_peer);
    task.w32_call_peer=33; task.blocked_ticks+=515; task.deliberate_blocked_ticks+=515;
    w32_latency_record(&task,&thread,26000,26515,task.blocked_ticks-515,W32_NATIVE_DIAGNOSTIC,CIUKI_SYS_CHANNEL_RECV);
    w32_latency_begin(&task,26515); CHECK(!task.w32_call_peer);
    w32_latency_record(&task,&thread,26515,26520,task.blocked_ticks,W32_COUNTER,0);
    g_ticks=27000; w32_activity_tick(&task); w32_activity_poll();
    CHECK(activity==3 && strstr(last,"longest=IPCReceive:2147483648:64:515 peer=33:registry"));
    task.w32_call_peer=34; w32_latency_record(&task,&thread,27000,27600,0,W32_NATIVE_DIAGNOSTIC,CIUKI_SYS_CHANNEL_SEND);
    CHECK(strstr(last,"name=IPCSend") && strstr(last," peer=34"));
    g_ticks=28000; w32_activity_tick(&task); w32_activity_poll();
    CHECK(activity==4 && strstr(last,"longest=IPCSend:2147483648:63:600 peer=34:-"));
    puts("PASS fx-q3ping activity peer: the process at the other end of the longest IPC call");
    puts("PASS fx-acc10 activity wait split: declared-wait blocked time and the longest call per window");
    puts("PASS Win32 independent activity: 6800 ms user work, one record/second, bounded IRQ capture, worker output, blocked time, overflow");
    puts("PASS Win32 syscall latency: 250/251 ms, wait classes, rate limit, suppression, activity CPU split");
    return 0;
}
